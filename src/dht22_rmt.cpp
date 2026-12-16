// DHT22 driver using the RMT peripheral. See dht22_rmt.h for the idea.
//
// One conversation (datasheet timing, "us" = microseconds):
//   1. we pull the line LOW for ~1.1 ms = "wake up, please measure"
//   2. we let go; the 10 kOhm pull-up brings the line HIGH
//   3. the sensor answers: LOW ~80 us, HIGH ~80 us = "I'm here"
//   4. 40 bits, each: LOW ~50 us, then HIGH ~26 us (0) or ~70 us (1)
//   5. a last LOW ~50 us, then the line stays HIGH (idle)
// The RMT records every LOW/HIGH stretch with its length, our own start signal included. When the
// line hasn't changed for longer than IDLE_END_US, it stops and calls onReceiveDone().
#include "dht22_rmt.h"
#include "driver/rmt_rx.h"
#include "driver/gpio.h"
#include "esp_rom_gpio.h"
#include "soc/gpio_sig_map.h"

namespace {

const uint32_t TICK_HZ = 1000000;     // RMT clock: 1 tick = 1 us, so durations are in microseconds
const uint32_t START_LOW_US = 1100;   // datasheet: host pulls low for at least 1 ms
const uint32_t IDLE_END_US = 3000;    // no change for 3 ms = conversation over. Must be longer than our
                                      // 1.1 ms start signal, which the RMT now records too.
const uint32_t GLITCH_NS = 3000;      // pulses shorter than 3 us are noise, the RMT ignores them
                                      // (real pulses are >= 25 us; 3 us is the hardware's maximum)
const uint32_t BIT_ONE_MIN_US = 48;   // a HIGH longer than this is a 1 (0 = ~26 us, 1 = ~70 us)
const size_t MAX_SYMBOLS = 64;        // a full frame is ~43 symbols (1 symbol = one LOW + one HIGH)

gpio_num_t dhtPin;
rmt_channel_handle_t rxChannel = nullptr;
QueueHandle_t doneQueue = nullptr;    // the interrupt drops "N symbols received" in here
rmt_symbol_word_t symbols[MAX_SYMBOLS];

// Runs in an interrupt when the RMT has finished recording: just hand the count to the task.
bool IRAM_ATTR onReceiveDone(rmt_channel_handle_t, const rmt_rx_done_event_data_t *data, void *) {
    BaseType_t higherPriorityWoken = pdFALSE;
    size_t count = data->num_symbols;
    xQueueSendFromISR(doneQueue, &count, &higherPriorityWoken);
    return higherPriorityWoken == pdTRUE;
}

struct Pulse {
    uint8_t level;      // 0 = LOW, 1 = HIGH
    uint16_t us;        // how long the line stayed at that level
};

bool within(uint16_t us, uint16_t lo, uint16_t hi) { return us >= lo && us <= hi; }

}  // namespace

bool dht22Begin(int pin) {
    dhtPin = (gpio_num_t)pin;

    rmt_rx_channel_config_t config = {};
    config.gpio_num = dhtPin;
    config.clk_src = RMT_CLK_SRC_DEFAULT;
    config.resolution_hz = TICK_HZ;
    config.mem_block_symbols = 48;        // one RMT memory block on the ESP32-S3: room for 48 symbols
    if (rmt_new_rx_channel(&config, &rxChannel) != ESP_OK) { rxChannel = nullptr; return false; }

    // If any later step fails, undo the channel, so dht22Read() sees "not set up" and returns
    // an error instead of using a half-finished setup.
    doneQueue = xQueueCreate(1, sizeof(size_t));
    rmt_rx_event_callbacks_t callbacks = {};
    callbacks.on_recv_done = onReceiveDone;
    if (!doneQueue || rmt_rx_register_event_callbacks(rxChannel, &callbacks, nullptr) != ESP_OK ||
        rmt_enable(rxChannel) != ESP_OK) {
        rmt_del_channel(rxChannel);
        rxChannel = nullptr;
        return false;
    }

    // The same pin also has to send our start signal. Open-drain output: writing 0 pulls the line
    // LOW, writing 1 lets go (the pull-up and the sensor decide the level). The RMT keeps listening
    // through the pin's input path the whole time.
    gpio_set_level(dhtPin, 1);
    gpio_set_direction(dhtPin, GPIO_MODE_INPUT_OUTPUT_OD);
    esp_rom_gpio_connect_out_signal(dhtPin, SIG_GPIO_OUT_IDX, false, false);
    return true;
}

Dht22Reading dht22Read() {
    Dht22Reading r;
    if (!rxChannel) return r;
    uint32_t t0 = micros();
    xQueueReset(doneQueue);

    // 1. Start recording BEFORE the start signal, so nothing can come "too late": the RMT simply
    //    records our 1.1 ms LOW as well, and the sensor's answer after it.
    rmt_receive_config_t rx = {};
    rx.signal_range_min_ns = GLITCH_NS;
    rx.signal_range_max_ns = IDLE_END_US * 1000;
    esp_err_t err = rmt_receive(rxChannel, symbols, sizeof(symbols), &rx);
    if (err != ESP_OK) {                  // e.g. a setting the hardware can't do: say so clearly
        Serial.printf("# dht22: RMT refused to start recording (%s)\n", esp_err_to_name(err));
        return r;
    }

    // 2. Start signal: LOW for 1.1 ms, then let go. vTaskSuspendAll() = "no other task may take
    //    the CPU for this 1.1 ms" (interrupts still run), so the LOW can't stretch past IDLE_END_US.
    //    The control task runs on the other core, so it isn't affected.
    vTaskSuspendAll();
    gpio_set_level(dhtPin, 0);
    delayMicroseconds(START_LOW_US);
    gpio_set_level(dhtPin, 1);
    xTaskResumeAll();

    // 3. Wait (without blocking other tasks) for the RMT to finish: the frame lasts ~5 ms.
    size_t count = 0;
    if (xQueueReceive(doneQueue, &count, pdMS_TO_TICKS(20)) != pdTRUE) {
        rmt_disable(rxChannel);           // nothing finished: reset the channel for next time
        rmt_enable(rxChannel);
        r.status = Dht22Status::NoResponse;
        r.durationUs = micros() - t0;
        return r;
    }

    // 4. Unpack the symbols into one list of LOW/HIGH stretches.
    Pulse pulses[2 * MAX_SYMBOLS];
    int n = 0;
    for (size_t i = 0; i < count && i < MAX_SYMBOLS; i++) {
        if (symbols[i].duration0) pulses[n++] = {(uint8_t)symbols[i].level0, (uint16_t)symbols[i].duration0};
        if (symbols[i].duration1) pulses[n++] = {(uint8_t)symbols[i].level1, (uint16_t)symbols[i].duration1};
    }

    // 5. Find the sensor's "I'm here": LOW ~80 us followed by HIGH ~80 us.
    int k = -1;
    for (int i = 0; i + 1 < n; i++) {
        if (pulses[i].level == 0 && within(pulses[i].us, 50, 120) &&
            pulses[i + 1].level == 1 && within(pulses[i + 1].us, 50, 120)) { k = i; break; }
    }
    r.durationUs = micros() - t0;
    r.rawPulses = n;                      // black box: keep the first pulses for the failure printout
    for (int i = 0; i < n && i < 8; i++) { r.rawLevel[i] = pulses[i].level; r.rawUs[i] = pulses[i].us; }
    if (k < 0) {
        r.status = n <= 3 ? Dht22Status::NoResponse : Dht22Status::BadFrame;
        return r;
    }
    r.responseLowUs = pulses[k].us;
    r.responseHighUs = pulses[k + 1].us;

    // 6. Read 40 bits: each one is a LOW (~50 us) then a HIGH whose length is the bit value.
    for (int b = 0; b < 40; b++) {
        int i = k + 2 + 2 * b;
        if (i + 1 >= n || pulses[i].level != 0 || pulses[i + 1].level != 1) return r;   // BadFrame
        if (!within(pulses[i].us, 30, 80) || !within(pulses[i + 1].us, 10, 95)) return r;
        r.bitHighUs[b] = pulses[i + 1].us;
        bool one = pulses[i + 1].us > BIT_ONE_MIN_US;
        r.bytes[b / 8] = (r.bytes[b / 8] << 1) | (one ? 1 : 0);   // first bit received = highest bit
        r.bitsReceived = b + 1;
    }

    // 7. Checksum: byte 5 must equal the lowest 8 bits of the sum of bytes 1..4.
    uint8_t sum = r.bytes[0] + r.bytes[1] + r.bytes[2] + r.bytes[3];
    if (sum != r.bytes[4]) { r.status = Dht22Status::Checksum; return r; }

    // 8. Turn the bytes into numbers. Both are sent as tenths: 0x0280 = 640 = 64.0 %.
    //    The top bit of the temperature is its sign (1 = below zero).
    r.humidityPct = ((r.bytes[0] << 8) | r.bytes[1]) / 10.0f;
    float t = (((r.bytes[2] & 0x7F) << 8) | r.bytes[3]) / 10.0f;
    r.temperatureC = (r.bytes[2] & 0x80) ? -t : t;

    // 9. Sanity check against the datasheet's range (0..100 %RH, -40..80 °C). A message that
    //    passes the checksum by luck but says 150 % is still wrong: report it, don't show it.
    if (r.humidityPct > 100.0f || r.temperatureC < -40.0f || r.temperatureC > 80.0f) {
        r.humidityPct = NAN;
        r.temperatureC = NAN;
        r.status = Dht22Status::BadFrame;
        return r;
    }
    r.status = Dht22Status::Ok;
    return r;
}

const char *dht22StatusText(Dht22Status s) {
    switch (s) {
        case Dht22Status::Ok: return "ok";
        case Dht22Status::NoResponse: return "no response";
        case Dht22Status::BadFrame: return "bad frame";
        case Dht22Status::Checksum: return "checksum wrong";
    }
    return "?";
}

void dht22PrintFrame(const Dht22Reading &r) {
    Serial.printf("# dht22 %s, read took %lu us, response LOW %u us / HIGH %u us, %d bits\n",
                  dht22StatusText(r.status), (unsigned long)r.durationUs, r.responseLowUs, r.responseHighUs,
                  r.bitsReceived);
    if (r.bitsReceived == 0) {            // no bits: show what the wire did instead
        Serial.printf("#   wire: %d stretches recorded:", r.rawPulses);
        for (int i = 0; i < r.rawPulses && i < 8; i++) Serial.printf(" %s %u us", r.rawLevel[i] ? "HIGH" : "LOW", r.rawUs[i]);
        Serial.println();
        return;
    }
    for (int byteIndex = 0; byteIndex < 5; byteIndex++) {
        Serial.printf("#   byte %d  HIGH us:", byteIndex + 1);   // e.g. "27 71 26 ..." -> bits 0 1 0
        for (int b = byteIndex * 8; b < byteIndex * 8 + 8 && b < r.bitsReceived; b++)
            Serial.printf(" %2u", r.bitHighUs[b]);
        Serial.print("  -> bits ");
        for (int b = byteIndex * 8; b < byteIndex * 8 + 8 && b < r.bitsReceived; b++)
            Serial.print(r.bitHighUs[b] > BIT_ONE_MIN_US ? '1' : '0');
        Serial.printf("  = 0x%02X\n", r.bytes[byteIndex]);
    }
}
