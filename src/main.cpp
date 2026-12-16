// Phase 4b, step 2: closed-loop light control with a PI controller, split into FreeRTOS tasks.
// The LDR on GPIO 4 measures the light; a PI controller dims the LED on GPIO 5 (PWM) so the
// light stays at the setpoint. At start-up we still sweep the LED 0..100 % once: the 0 % and
// 100 % readings are the calibration that turns millivolts into light 0..100 %.
//
// Tasks (each one is its own little loop; FreeRTOS switches between them):
//   control  every 50 ms, highest priority: read LDR -> PI -> PWM, hand a sample to the log task
//   log      prints each sample as a CSV line: time_ms,setpoint,measurement,output
//   input    button (cycle setpoint 30/50/70 %) and serial commands
//   sensor   AHT10 + DHT22 every 2 s (the DHT22 can't be read faster)
//   display  OLED 5x per second
//   network  Wi-Fi + MQTT: connect, report IP/RSSI, publish readings every 5 s
//
// Serial commands (end with Enter): a number 0..100 = new setpoint, "p" = P only, "pi" = PI,
// "fast" = CSV line every 50 ms (for step-response plots), "slow" = every 1 s (default),
// "dht" = print the next DHT22 frame pulse by pulse.
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>         // drawing: text, lines, shapes
#include <Adafruit_SSD1306.h>    // talks to the SSD1306 display chip
#include <Adafruit_AHTX0.h>     // talks to the AHT10 temperature/humidity sensor
#include "dht22_rmt.h"          // our own DHT22 driver: the RMT hardware times the pulses
#include <WiFi.h>
#include <PubSubClient.h>       // MQTT client: publishes readings to the broker over TCP
#include "secrets.h"            // WIFI_SSID, WIFI_PASSWORD, MQTT_HOST, MQTT_PORT (never committed)

const int I2C_SDA = 8;
const int I2C_SCL = 9;
const uint8_t OLED_ADDRESS = 0x3C;
const int BUTTON_PIN = 7;
const int LED_PIN = 5;           // actuator: LED + 220 Ω, dimmed with PWM
const int LDR_PIN = 4;           // sensor: LDR / 10 kΩ divider, ADC1 channel 3
const int DHT_PIN = 6;           // DHT22 DATA, 10 kΩ pull-up to 3.3 V
const uint32_t SENSOR_PERIOD_MS = 2000;   // the DHT22 needs >= 2 s between readings

const uint32_t PWM_FREQ_HZ = 5000;   // far faster than the eye or the LDR can follow
const uint8_t PWM_BITS = 10;         // duty 0..1023
const int PWM_MAX = (1 << PWM_BITS) - 1;
const int LDR_SAMPLES = 16;          // average this many ADC readings to smooth out noise
const unsigned long LDR_SETTLE_MS = 400;     // the LDR needs time to react after a light change

// Controller settings. Start values; Test 1 and Test 3 are where we tune them.
const uint32_t CONTROL_PERIOD_MS = 50;
const float DT_S = CONTROL_PERIOD_MS / 1000.0f;   // the same period in seconds
// The controller's output is "light % to aim for" (ledForLight() turns it into LED %),
// so the loop behaves about the same at every setpoint.
const float KP = 0.2f;           // % light demand per % error
const float KI = 4.0f;           // % light demand per (% error x second)
const float SETPOINTS[] = {30, 50, 70};          // the button cycles through these (%)
const int SETPOINT_COUNT = sizeof(SETPOINTS) / sizeof(SETPOINTS[0]);

// 128 x 64 pixels; -1 = the module has no reset pin.
Adafruit_SSD1306 display(128, 64, &Wire, -1);
Adafruit_AHTX0 aht;

// Everything the tasks share. Only touch it while holding stateMutex,
// otherwise one task could read it halfway through another task's update.
struct SharedState {
    float setpoint = 50;         // %
    bool usePI = true;           // false = P only (Test 3)
    float measurement = NAN;     // light %, NAN = calibration failed
    float output = 0;            // LED %
    float temperatureC = NAN;    // AHT10
    float humidityPct = NAN;
    float dhtTemperatureC = NAN; // DHT22
    float dhtHumidityPct = NAN;
    bool wifiUp = false;
    int wifiRssi = 0;            // signal strength in dBm: -30 great ... -90 barely
};
SharedState state;
SemaphoreHandle_t stateMutex;
SemaphoreHandle_t i2cMutex;      // the OLED and the AHT10 share one I2C bus: one task at a time

// One CSV line, passed from the control task to the log task through a queue.
struct LogSample {
    uint32_t timeMs;
    float setpoint, measurement, output;
};
QueueHandle_t logQueue;

uint32_t darkMv = 0;             // calibration: LDR voltage with the LED off
uint32_t brightMv = 0;           // calibration: LDR voltage with the LED fully on

// The sweep's result: lightAt[i] = light % measured with the LED at i x 10 %.
// The curve is very uneven (LED 0 -> 10 % already gives ~40 % light), so the controller asks
// for "light %" and ledForLight() reads this table backwards to find the LED % that gives it.
const int SWEEP_POINTS = 11;
float lightAt[SWEEP_POINTS];

bool oledFound() {
    Wire.beginTransmission(OLED_ADDRESS);
    return Wire.endTransmission() == 0;      // 0 = the display answered (ACK)
}

void setLed(float pct) {
    ledcWrite(LED_PIN, (uint32_t)(constrain(pct, 0.0f, 100.0f) * PWM_MAX / 100.0f));
}

// Average several readings: one ADC reading jumps by tens of mV, the average is steady.
uint32_t readLdrMv() {
    uint32_t sum = 0;
    for (int i = 0; i < LDR_SAMPLES; i++) sum += analogReadMilliVolts(LDR_PIN);
    return sum / LDR_SAMPLES;
}

// 0 % = as dark as with the LED off, 100 % = as bright as with the LED fully on.
float toLightPct(uint32_t mv) {
    if (brightMv <= darkMv + 50) return NAN;     // calibration failed: LED doesn't reach the LDR
    float pct = 100.0f * ((float)mv - darkMv) / (brightMv - darkMv);
    return constrain(pct, 0.0f, 100.0f);
}

// Step the LED 0, 10, ... 100 % and record what the LDR sees: the open-loop curve.
void sweepAndCalibrate() {
    uint32_t mv[SWEEP_POINTS];
    Serial.println("# sweep: led_pct,ldr_mv");
    for (int i = 0; i < SWEEP_POINTS; i++) {
        setLed(i * 10);
        delay(LDR_SETTLE_MS);
        mv[i] = readLdrMv();
        Serial.printf("# %d,%lu\n", i * 10, (unsigned long)mv[i]);
    }
    setLed(0);
    darkMv = mv[0];
    brightMv = mv[SWEEP_POINTS - 1];
    Serial.printf("# calibration: dark=%lu mV  bright=%lu mV\n", (unsigned long)darkMv, (unsigned long)brightMv);
    if (brightMv <= darkMv + 50) Serial.println("# WARNING: LED barely changes the LDR. Point them at each other / check wiring.");

    // Turn the millivolts into light %. Noise can make a point slightly lower than the one
    // before it; force the table to only go up, so reading it backwards has one answer.
    for (int i = 0; i < SWEEP_POINTS; i++) {
        float pct = toLightPct(mv[i]);
        if (isnan(pct)) pct = i * 10;            // calibration failed: fall back to a straight line
        lightAt[i] = (i > 0 && pct < lightAt[i - 1]) ? lightAt[i - 1] : pct;
    }
    lightAt[0] = 0;
    lightAt[SWEEP_POINTS - 1] = 100;
}

// Read the sweep table backwards: which LED % gives this much light?
// Find the two sweep points around the wanted light and draw a straight line between them.
float ledForLight(float light) {
    if (light <= 0) return 0;
    for (int i = 1; i < SWEEP_POINTS; i++) {
        if (light <= lightAt[i]) {
            float span = lightAt[i] - lightAt[i - 1];
            float frac = span > 0 ? (light - lightAt[i - 1]) / span : 0;
            return (i - 1 + frac) * 10;
        }
    }
    return 100;
}

// ---------------------------------------------------------------- control task
void controlTask(void *) {
    float integral = 0;          // the I part's memory: summed-up past error
    bool wasPI = true;
    TickType_t lastWake = xTaskGetTickCount();

    while (true) {
        // Sleep until exactly 50 ms after the last wake-up. Unlike delay(50), the time the
        // work itself takes doesn't add up, so the period stays fixed (the PI maths relies on DT_S).
        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(CONTROL_PERIOD_MS));

        xSemaphoreTake(stateMutex, portMAX_DELAY);
        float setpoint = state.setpoint;
        bool usePI = state.usePI;
        xSemaphoreGive(stateMutex);

        float measurement = toLightPct(readLdrMv());
        float output = 0;
        if (usePI != wasPI) integral = 0;    // start each mode from a clean slate
        wasPI = usePI;

        if (!isnan(measurement)) {
            float error = setpoint - measurement;
            float newIntegral = usePI ? integral + KI * error * DT_S : 0;
            float u = KP * error + newIntegral;

            // Anti-windup: the LED can't go past 0 or 100 %. While it is stuck at a limit,
            // don't keep growing the integral in that direction, or it overshoots badly later.
            // u is "how much light to aim for" (%), so its limits are 0 and 100 % too.
            float demand;
            if (u > 100) {
                demand = 100;
                if (error < 0) integral = newIntegral;   // only accept changes that pull it back
            } else if (u < 0) {
                demand = 0;
                if (error > 0) integral = newIntegral;
            } else {
                demand = u;
                integral = newIntegral;
            }
            output = ledForLight(demand);        // straighten the uneven LED -> light curve
        }
        setLed(output);

        xSemaphoreTake(stateMutex, portMAX_DELAY);
        state.measurement = measurement;
        state.output = output;
        xSemaphoreGive(stateMutex);

        LogSample s = {millis(), setpoint, measurement, output};
        xQueueSend(logQueue, &s, 0);         // 0 = don't wait: if the queue is full, drop the sample
    }
}

// ---------------------------------------------------------------- log task
// The control loop always runs every 50 ms; this only decides how many samples get printed.
// Normal: 1 line per second (every 20th sample). "fast" over serial: all of them, for step-response tests.
const int SLOW_LOG_EVERY = 1000 / CONTROL_PERIOD_MS;
volatile bool fastLog = false;   // volatile: written by the input task, read by the log task

void logTask(void *) {
    LogSample s;
    uint32_t count = 0;
    while (true) {
        // Sleeps until the control task puts something in the queue.
        if (xQueueReceive(logQueue, &s, portMAX_DELAY) == pdTRUE) {
            if (!fastLog && count++ % SLOW_LOG_EVERY != 0) continue;   // skip this one
            Serial.printf("%lu,%.0f,%.1f,%.1f\n", (unsigned long)s.timeMs, s.setpoint,
                          isnan(s.measurement) ? -1.0f : s.measurement, s.output);
        }
    }
}

// ---------------------------------------------------------------- input task
void setSetpoint(float sp) {
    sp = constrain(sp, 0.0f, 100.0f);
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    state.setpoint = sp;
    xSemaphoreGive(stateMutex);
    Serial.printf("# setpoint %.0f\n", sp);
}

void setMode(bool usePI) {
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    state.usePI = usePI;
    xSemaphoreGive(stateMutex);
    Serial.println(usePI ? "# mode PI" : "# mode P");
}

volatile bool dhtShowFrame = false;   // set by the "dht" command, cleared by the sensor task

void handleCommand(String cmd) {
    cmd.trim();
    cmd.toLowerCase();
    if (cmd == "p") setMode(false);
    else if (cmd == "pi") setMode(true);
    else if (cmd == "fast") { fastLog = true; Serial.println("# log every 50 ms"); }
    else if (cmd == "slow") { fastLog = false; Serial.println("# log every 1 s"); }
    else if (cmd == "dht") { dhtShowFrame = true; Serial.println("# next DHT22 frame follows"); }
    else if (cmd.length() > 0 && isDigit(cmd[0])) setSetpoint(cmd.toFloat());
    else if (cmd.length() > 0) Serial.println("# commands: 0..100 = setpoint, p = P only, pi = PI, fast/slow = log rate, dht = show a DHT22 frame");
}

void inputTask(void *) {
    bool lastDown = false;
    int spIndex = 1;             // SETPOINTS[1] = 50 %, the start value
    String line;
    while (true) {
        // Button: act on the moment it goes down (an "edge"), not while it is held.
        bool down = digitalRead(BUTTON_PIN) == LOW;
        if (down && !lastDown) {
            spIndex = (spIndex + 1) % SETPOINT_COUNT;
            setSetpoint(SETPOINTS[spIndex]);
        }
        lastDown = down;

        // Serial: collect characters until Enter, then run the line as a command.
        while (Serial.available()) {
            char c = Serial.read();
            if (c == '\n' || c == '\r') {
                handleCommand(line);
                line = "";
            } else if (line.length() < 16) {
                line += c;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));       // 20 ms between checks also debounces the button
    }
}

// ---------------------------------------------------------------- sensor task
void sensorTask(void *) {
    while (true) {
        sensors_event_t humidity, temp;      // the library fills these two in
        xSemaphoreTake(i2cMutex, portMAX_DELAY);
        bool ok = aht.getEvent(&humidity, &temp);
        xSemaphoreGive(i2cMutex);

        // The DHT22 has its own pin, so no i2cMutex. One read = one 40-bit conversation (~6 ms).
        // The RMT times the pulses, so interrupts stay on: a bad frame gives NAN, never a crash.
        Dht22Reading dhtReading = dht22Read();
        bool retried = false;
        if (dhtReading.status == Dht22Status::NoResponse) {
            retried = true;
            // About 1 read in 16 gets no answer from the sensor. Show why, then ask once more.
            // Only for "no answer": after a broken message the sensor did measure, and it won't
            // talk again for 2 s, so asking again 0.2 s later would just fail a second time.
            Serial.printf("# DHT22 first try failed: %s, trying again\n", dht22StatusText(dhtReading.status));
            dht22PrintFrame(dhtReading);
            vTaskDelay(pdMS_TO_TICKS(200));
            dhtReading = dht22Read();
            if (dhtReading.status == Dht22Status::Ok) Serial.println("# DHT22 second try ok");
        }
        float dhtT = dhtReading.temperatureC;
        float dhtH = dhtReading.humidityPct;

        xSemaphoreTake(stateMutex, portMAX_DELAY);
        state.temperatureC = ok ? temp.temperature : NAN;   // NAN shows "--", not a stale value
        state.humidityPct = ok ? humidity.relative_humidity : NAN;
        state.dhtTemperatureC = dhtT;
        state.dhtHumidityPct = dhtH;
        xSemaphoreGive(stateMutex);
        if (!ok) Serial.println("# AHT10 read failed");
        if (dhtReading.status != Dht22Status::Ok)
            Serial.printf("# DHT22 read failed: %s\n", dht22StatusText(dhtReading.status));
        // Failures show their pulses (the black box), but only once: after a retry the first
        // try's printout above already shows them.
        if (dhtShowFrame || (dhtReading.status != Dht22Status::Ok && !retried)) {
            dht22PrintFrame(dhtReading);
            dhtShowFrame = false;
        }
        // '#' = comment line, so plot_log.py skips it. Lets us compare the two sensors.
        Serial.printf("# env aht=%.1fC %.0f%% dht=%.1fC %.0f%%\n",
                      ok ? temp.temperature : NAN, ok ? humidity.relative_humidity : NAN, dhtT, dhtH);

        vTaskDelay(pdMS_TO_TICKS(SENSOR_PERIOD_MS));
    }
}

// ---------------------------------------------------------------- display task
void printPctBig(const char *label, float pct) {
    display.setTextSize(1);                  // 6 x 8 pixels per character
    display.println(label);
    display.setTextSize(2);                  // 12 x 16 pixels: 5 characters fit across
    if (isnan(pct)) display.println("--");
    else display.printf("%.0f%%\n", pct);
}

// Two lines per sensor, max 10 characters each:  "AHT 23.4C" / "    45%RH"
void printEnv(const char *name, float tempC, float humPct) {
    if (isnan(tempC)) display.printf("%s --C\n", name);
    else display.printf("%s %.1fC\n", name, tempC);
    if (isnan(humPct)) display.println("    --%RH");
    else display.printf("    %.0f%%RH\n", humPct);
}

void displayTask(void *) {
    while (true) {
        xSemaphoreTake(stateMutex, portMAX_DELAY);
        SharedState s = state;               // take a copy, then let go of the mutex quickly
        xSemaphoreGive(stateMutex);

        // The library draws into a buffer in RAM; display.display() sends it over I2C.
        display.clearDisplay();
        display.setCursor(0, 0);
        printPctBig("setpoint", s.setpoint);
        printPctBig("light", s.measurement);
        printPctBig("LED", s.output);
        display.setTextSize(1);
        display.println(s.usePI ? "mode PI" : "mode P");
        // 7 lines used (y 0..79), 6 left: the two sensors stacked so they're easy to compare.
        display.println();
        printEnv("AHT", s.temperatureC, s.humidityPct);
        printEnv("DHT", s.dhtTemperatureC, s.dhtHumidityPct);
        if (s.wifiUp) display.printf("WiFi %ddB\n", s.wifiRssi);   // the last free line
        else display.println("WiFi --");

        xSemaphoreTake(i2cMutex, portMAX_DELAY);
        display.display();                   // ~0.1 s over I2C
        xSemaphoreGive(i2cMutex);

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

// ---------------------------------------------------------------- network task
// Wi-Fi and MQTT can take seconds to connect, so they get their own low-priority task on core 0:
// the control loop (core 1) never waits for the network.
const uint32_t WIFI_CHECK_MS = 5000;
const uint32_t WIFI_RETRY_MS = 15000;    // no Wi-Fi after this long: start over
const uint32_t MQTT_RETRY_MS = 5000;     // wait this long between broker connect attempts
const uint32_t MQTT_PUBLISH_MS = 5000;   // publish sensor readings every 5 s
const uint32_t NET_TICK_MS = 100;        // short tick so mqtt.loop() stays responsive
const char *MQTT_CLIENT_ID = "esp32-sensor-node";

// Format a float into a short string and publish it; skip NAN so we never publish bad readings.
bool publishFloat(PubSubClient &mqtt, const char *topic, float val, int decimals) {
    if (isnan(val)) return true;
    char buf[16];
    snprintf(buf, sizeof(buf), "%.*f", decimals, val);
    return mqtt.publish(topic, buf);
}

void networkTask(void *) {
    WiFi.mode(WIFI_STA);                  // "station": join a network, like a phone does
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    WiFiClient tcpClient;                 // the raw TCP pipe underneath MQTT
    PubSubClient mqtt(tcpClient);         // speaks MQTT over that TCP pipe
    mqtt.setServer(MQTT_HOST, MQTT_PORT);
    mqtt.setSocketTimeout(2);             // fail fast (2 s) if broker is unreachable

    uint32_t lastWifiAttempt = millis();
    uint32_t lastWifiReport = 0;
    uint32_t lastMqttAttempt = 0;
    uint32_t lastPublish = 0;
    bool wasUp = false;
    bool triedMqtt = false;
    bool publishedOnce = false;

    while (true) {
        uint32_t now = millis();
        bool up = WiFi.status() == WL_CONNECTED;

        if (up && !wasUp) {
            Serial.printf("# wifi connected ip=%s\n", WiFi.localIP().toString().c_str());
            lastWifiReport = 0;           // report RSSI right away
        } else if (!up && wasUp) {
            Serial.println("# wifi lost");
            lastWifiAttempt = now;
        } else if (!up && now - lastWifiAttempt >= WIFI_RETRY_MS) {
            Serial.println("# wifi retry");
            WiFi.disconnect();
            WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
            lastWifiAttempt = now;
        }
        wasUp = up;

        if (lastWifiReport == 0 || now - lastWifiReport >= WIFI_CHECK_MS) {
            int rssi = up ? WiFi.RSSI() : 0;
            if (up) Serial.printf("# wifi rssi=%d dBm\n", rssi);
            xSemaphoreTake(stateMutex, portMAX_DELAY);
            state.wifiUp = up;
            state.wifiRssi = rssi;
            xSemaphoreGive(stateMutex);
            lastWifiReport = now;
        }

        if (up) {
            if (!mqtt.connected()) {
                if (!triedMqtt || now - lastMqttAttempt >= MQTT_RETRY_MS) {
                    triedMqtt = true;
                    lastMqttAttempt = now;
                    if (mqtt.connect(MQTT_CLIENT_ID)) {
                        Serial.printf("# mqtt connected broker=%s:%d\n", MQTT_HOST, MQTT_PORT);
                        publishedOnce = false;     // publish right away on connect
                    } else {
                        Serial.printf("# mqtt connect failed rc=%d\n", mqtt.state());
                    }
                }
            } else {
                mqtt.loop();                       // keep-alive pings and incoming messages
                if (!publishedOnce || now - lastPublish >= MQTT_PUBLISH_MS) {
                    xSemaphoreTake(stateMutex, portMAX_DELAY);
                    SharedState s = state;         // copy quickly, release the mutex
                    xSemaphoreGive(stateMutex);

                    bool ok = true;
                    ok &= publishFloat(mqtt, "esp32/aht10/temperature_c", s.temperatureC, 1);
                    ok &= publishFloat(mqtt, "esp32/aht10/humidity_pct", s.humidityPct, 1);
                    ok &= publishFloat(mqtt, "esp32/dht22/temperature_c", s.dhtTemperatureC, 1);
                    ok &= publishFloat(mqtt, "esp32/dht22/humidity_pct", s.dhtHumidityPct, 1);
                    ok &= publishFloat(mqtt, "esp32/light/setpoint_pct", s.setpoint, 0);
                    ok &= publishFloat(mqtt, "esp32/light/measurement_pct", s.measurement, 1);
                    ok &= publishFloat(mqtt, "esp32/light/led_pct", s.output, 1);
                    ok &= mqtt.publish("esp32/light/mode", s.usePI ? "PI" : "P");
                    ok &= publishFloat(mqtt, "esp32/wifi/rssi_dbm", s.wifiRssi, 0);

                    Serial.println(ok ? "# mqtt published" : "# mqtt publish failed");
                    lastPublish = now;
                    publishedOnce = true;
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(NET_TICK_MS));
    }
}

// ---------------------------------------------------------------- start-up
void setup() {
    Serial.begin(115200);
    delay(500);
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    Wire.begin(I2C_SDA, I2C_SCL);            // must come before any device uses the bus

    // display.begin() only reserves memory; it doesn't check the display is there.
    // So check for the ACK ourselves first and stop with a clear message if it's missing.
    // The last argument (false) stops the library from restarting I2C on its default
    // pins, which would undo our Wire.begin(8, 9).
    if (!oledFound() || !display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, true, false)) {
        Serial.println("OLED not found at 0x3C: check wiring");
        while (true) {
            delay(1000);                     // nothing useful to do without a display
        }
    }

    // Without the sensor we can still run: the screen shows "--" and Serial says why.
    if (!aht.begin(&Wire)) {
        Serial.println("# AHT10 not found at 0x38: check wiring");
    }
    if (!dht22Begin(DHT_PIN)) {   // sets up the RMT channel; the DHT22 has no "are you there?" check
        Serial.println("# DHT22: RMT channel setup failed");
    }

    // The module sits sideways on the breadboard, so rotate the picture 90 degrees.
    display.setRotation(1);       // now 64 px wide, 128 px tall: 10 characters per line at size 1
    display.setTextWrap(false);   // cut off overlong text instead of spilling onto the next line
    display.setTextColor(SSD1306_WHITE);

    ledcAttach(LED_PIN, PWM_FREQ_HZ, PWM_BITS);       // GPIO 5 becomes a PWM output
    analogSetPinAttenuation(LDR_PIN, ADC_11db);       // measure the full 0..~3.1 V range

    display.clearDisplay();
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("calibrating");
    display.println("keep the");
    display.println("light");
    display.println("steady...");
    display.display();
    sweepAndCalibrate();          // runs before the tasks exist, so nothing else uses the LED/ADC

    stateMutex = xSemaphoreCreateMutex();
    i2cMutex = xSemaphoreCreateMutex();
    logQueue = xQueueCreate(20, sizeof(LogSample));   // room for 1 s of samples

    Serial.println("# Phase 4b closed loop. Button = next setpoint. Serial: 0..100, p, pi");
    Serial.println("time_ms,setpoint,measurement,output");

    // name, stack size (bytes), parameter, priority (higher runs first), handle, CPU core.
    // The control task gets core 1 and the top priority, so a slow OLED update can't delay it.
    xTaskCreatePinnedToCore(controlTask, "control", 4096, nullptr, 3, nullptr, 1);
    xTaskCreatePinnedToCore(logTask, "log", 4096, nullptr, 2, nullptr, 0);
    xTaskCreatePinnedToCore(inputTask, "input", 4096, nullptr, 2, nullptr, 0);
    xTaskCreatePinnedToCore(sensorTask, "sensor", 4096, nullptr, 1, nullptr, 0);
    xTaskCreatePinnedToCore(displayTask, "display", 4096, nullptr, 1, nullptr, 0);
    xTaskCreatePinnedToCore(networkTask, "network", 8192, nullptr, 1, nullptr, 0);   // Wi-Fi + MQTT need a bigger stack
}

void loop() {
    vTaskDelete(nullptr);         // all work happens in the tasks; remove the Arduino loop task
}
