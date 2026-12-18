# ESP32-S3 Sensor Node

An ESP32-S3 sensor node built step by step on a breadboard: FreeRTOS tasks, I2C sensors, an OLED display and a closed-loop PI light controller with measured results. It publishes its readings over Wi-Fi to an MQTT broker, and reads a DHT22 with its own driver built on the RMT peripheral.

**Hardware:** ESP32-S3-WROOM-1 (N8R2) dev board · AHT10 temperature/humidity (I2C) · DHT22 temperature/humidity (one-wire, 10 kΩ pull-up) · SSD1306 0.96" OLED (I2C) · LDR + 10 kΩ divider · LED + 220 Ω · push button
**Software:** C++ on Arduino-ESP32 (FreeRTOS underneath), PlatformIO, Python for plotting

<img src="docs/photos/phase4b-closed-loop-oled.jpg" alt="Phase 4b running: setpoint 50 %, light 50 %, LED 10 %, PI mode" width="360">

## Phase 4b: closed-loop light control (PI)

An LED shines on an LDR. The firmware keeps the light the LDR measures at a setpoint (30 / 50 / 70 %, chosen with the button or over serial) by dimming the LED with PWM.

```
setpoint ──► (+) ──► PI ──► lookup table ──► PWM ──► LED ~~light~~► LDR ──► ADC ─┐
              ▲ −                                                                │
              └──────────────────────── measured light % ◄───────────────────────┘
```

**How it works**
- **FreeRTOS tasks:** a control task runs every 50 ms with `vTaskDelayUntil` at the highest priority on its own core. The other tasks are lower priority: logging, input (button and serial), a sensor task that reads the AHT10 and the DHT22 every 2 s, the OLED, and a network task for Wi-Fi and MQTT (see Phase 5). Shared data and the I2C bus are protected by mutexes, and samples reach the log task through a queue, so slow serial output never delays the control loop.
- **Calibration:** at start-up the LED is swept 0 → 100 % and the LDR voltage recorded. LED off = 0 % light, full on = 100 %.
- **Linearisation:** the LED → light curve is strongly non-linear (the first 10 % of LED power already gives 44 % of the light). A first try with plain PI oscillated at 30 % and was slow at 70 %. The controller now asks for *light %*, and the start-up sweep, read backwards as a lookup table, turns that into the LED % that produces it. One set of gains then works at every setpoint.
- **PI controller:** `Kp = 0.2`, `Ki = 4.0 /s`, output clamped to 0–100 %, anti-windup by conditional integration. Typing `p` / `pi` in the serial monitor switches between P only and PI.

**Results** (full write-up: [test notes](docs/test-notes/phase4b-closed-loop.md))

| Test | Result |
|---|---|
| Step response 30 ↔ 50 ↔ 70 % | settles within ±3 % in 0.5–0.85 s, overshoot < 2 %, no steady-state error |
| Disturbance (phone flashlight) | the LED dims to hold the setpoint; a light brighter than the setpoint saturates the LED at 0 % |
| P only vs PI | P only leaves a steady-state error of ~32 % (light 18 % instead of 50 %); PI removes it within ~1 s |

![Step response](docs/plots/phase4b-test1-step-response.png)

Plots are made from the serial log with [`tools/plot_log.py`](tools/plot_log.py), which also prints settling time, overshoot and steady-state error for each step.

## Phase 5: Wi-Fi, MQTT and DHT22

<img src="docs/photos/phase5-joined-board-oled.jpg" alt="Phase 5 on the joined breadboard: the OLED shows setpoint, light, LED, AHT10 and DHT22 readings and Wi-Fi signal" width="360">

**Network task**
- Wi-Fi and MQTT run in their own low-priority task on core 0. Connecting can take seconds; the control loop on core 1 never waits for it.
- Wi-Fi: if there is no connection after 15 s, the task starts over. When connected, it prints the IP address, and every 5 s the signal strength (RSSI) on serial and on the OLED.
- MQTT ([PubSubClient](https://github.com/knolleary/pubsubclient)): if the broker is not reachable, the task tries again every 5 s. Once connected, it publishes every 5 s:

| Topic | Value |
|---|---|
| `esp32/aht10/temperature_c`, `esp32/aht10/humidity_pct` | AHT10 reading |
| `esp32/dht22/temperature_c`, `esp32/dht22/humidity_pct` | DHT22 reading |
| `esp32/light/setpoint_pct` | light setpoint (%) |
| `esp32/light/measurement_pct` | measured light (%) |
| `esp32/light/led_pct` | LED output (%) |
| `esp32/light/mode` | `PI` or `P` |
| `esp32/wifi/rssi_dbm` | Wi-Fi signal strength (dBm) |

A failed sensor reading is skipped, not published as a number.

**Credentials:** Wi-Fi name, password and broker address live in `include/secrets.h`, which is not committed. Copy [`include/secrets.example.h`](include/secrets.example.h) to `secrets.h` and fill it in.

**Local broker:** the broker is Mosquitto on a Windows PC. [`tools/mqtt_dev.ps1`](tools/mqtt_dev.ps1) `setup` is run once: Mosquitto listens on the network, starts only by hand, and gets a firewall rule for port 1883 (Private networks only, off by default). [`mqtt_on.cmd`](tools/mqtt_on.cmd) starts the broker and opens the port; [`mqtt_off.cmd`](tools/mqtt_off.cmd) closes the port and stops the broker, so nothing listens on other networks.

**DHT22 driver** ([`src/dht22_rmt.cpp`](src/dht22_rmt.cpp))
- Written from the datasheet. The Adafruit library I used first timed the DHT22's pulses by polling the pin with interrupts off. On the ESP32 a missing pulse kept interrupts off for about 0.4 s, long enough to trip the interrupt watchdog and reboot the board.
- Here the RMT peripheral records the length of every pulse in hardware (1 µs per tick). Interrupts stay on; the CPU only sends the start signal and decodes the recorded pulses.
- Every read is checked: the sensor's response pulse, the width of each of the 40 bits, the checksum and the datasheet range. Errors are reported separately as `NoResponse`, `BadFrame` or `Checksum`; the value then shows `--`, the board keeps running.
- About 1 request in 16 gets no response, so the sensor task asks once more after 200 ms. The serial command `dht` prints the next frame pulse by pulse.

## Earlier steps

| Phase | What | Notes |
|---|---|---|
| 1 | Onboard RGB LED blink, serial output | toolchain and USB serial check |
| 2 | LED (220 Ω) on GPIO 5, button on GPIO 7 | internal pull-up, press/release edge detection ([photo](docs/photos/phase2-led-blink.jpg)) |
| 3 | SSD1306 OLED + AHT10 on one I2C bus (GPIO 8/9) | ACK check before init, missing sensor shown as `--` ([photo](docs/photos/phase3-aht10-and-oled.jpg)) |

**Phase 3 debugging:** the AHT10 only appeared now and then. I wrote an [I2C scanner](tools/i2c_scanner.cpp) that also reads the idle level of SDA/SCL and separates "no device" from bus errors. The log traced the fault to an intermittent contact on the module's unsoldered header, not to the code: [debugging note](docs/test-notes/phase3-i2c-intermittent-contact.md).

## Planned next

Modbus-TCP server · task watchdog and sensor fault detection · own AHT10 driver written from the datasheet, with measured I2C timings.

## Repository layout

| Path | Contents |
|---|---|
| [`src/main.cpp`](src/main.cpp) | current firmware: closed loop, sensors, OLED, Wi-Fi + MQTT |
| [`src/dht22_rmt.h`](src/dht22_rmt.h), [`src/dht22_rmt.cpp`](src/dht22_rmt.cpp) | own DHT22 driver using the RMT peripheral |
| [`include/secrets.example.h`](include/secrets.example.h) | template for `secrets.h` (Wi-Fi and broker settings, not committed) |
| [`tools/`](tools) | I2C scanner, open-loop sweep firmware, log plotter, breadboard layout server, MQTT broker on/off scripts |
| [`docs/test-notes/`](docs/test-notes) | test write-ups, incl. [debugging an intermittent I2C contact](docs/test-notes/phase3-i2c-intermittent-contact.md) |
| [`docs/plots/`](docs/plots), [`docs/photos/`](docs/photos) | measured plots and photos of each phase |
| [`docs/breadboard/`](docs/breadboard) | wiring as data (`layout.json`) and a page that draws and checks it |
| [`warmup/`](warmup) | small C++ warm-up exercises from before the hardware arrived |

## Build

Open the folder in VS Code with PlatformIO. Copy `include/secrets.example.h` to `include/secrets.h` and fill it in. Then run **Upload**, then **Monitor** (115200 baud). The upload/monitor port in [`platformio.ini`](platformio.ini) is `COM8`; change it to match your board.
