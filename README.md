# ESP32-S3 Sensor Node

An ESP32-S3 sensor node built step by step on a breadboard: FreeRTOS tasks, I2C sensors, an OLED display and a closed-loop PI light controller with measured results. Planned next: Wi-Fi + MQTT, a Modbus-TCP server, a watchdog with sensor fault detection, and my own AHT10 driver written from the datasheet.

**Hardware:** ESP32-S3-WROOM-1 (N8R2) dev board · AHT10 temperature/humidity (I2C) · SSD1306 0.96" OLED (I2C) · LDR + 10 kΩ divider · LED + 220 Ω · push button
**Software:** C++ on Arduino-ESP32 (FreeRTOS underneath), PlatformIO, Python for plotting

![Phase 4b running: setpoint 50 %, light 50 %, LED 10 %, PI mode](docs/photos/phase4b-closed-loop-oled.jpg)

## Progress

| Phase | What | Status |
|---|---|---|
| 1 | Blink the onboard RGB LED, print over serial | ✅ |
| 2 | External LED on GPIO 5, button on GPIO 7 | ✅ |
| 3 | SSD1306 OLED and AHT10 on a shared I2C bus (GPIO 8/9), I2C scanner tool | ✅ |
| 4b | **Closed-loop light control with a PI controller in FreeRTOS tasks** | ✅ |
| 4 | DHT22 | ⬜ |
| 5 | Wi-Fi + MQTT publishing | ⬜ |
| 6 | Modbus-TCP server | ⬜ |
| 7 | Watchdog + sensor fault detection | ⬜ |
| 8 | Own AHT10 driver from the datasheet, measured timings | ⬜ |

## Phase 1: first contact with the board

The onboard RGB LED cycles red → green → off every 1.5 s, and the board prints a hello message and its uptime over USB serial (CH343 USB-UART, 115200 baud). This step proved the toolchain, the upload path and the serial link before any wiring.

## Phase 2: external LED and button

<img src="docs/photos/phase2-led-blink.jpg" alt="Phase 2: LED on GPIO 5 and button on GPIO 7" width="300" align="right">

- **Output:** an LED with a 220 Ω series resistor on GPIO 5. The resistor limits the current to a few mA, which keeps both the LED and the GPIO pin safe.
- **Input:** a push button from GPIO 7 to GND, read with the internal pull-up (`INPUT_PULLUP`). Released = HIGH, pressed = LOW, so no external resistor is needed.
- The LED lights only while the button is held, and each press and release is printed once over serial (edge detection, not level).

<br clear="right">

## Phase 3: I2C display and sensor

<img src="docs/photos/phase3-aht10-and-oled.jpg" alt="Phase 3: AHT10 and OLED on the I2C bus" width="300" align="right">

- **Shared I2C bus** on SDA = GPIO 8 / SCL = GPIO 9 with two devices: the SSD1306 OLED (address 0x3C) and the AHT10 temperature/humidity sensor (0x38).
- The firmware checks that the OLED answers (I2C ACK) before initialising it, and a missing AHT10 is reported over serial and shown as `--` instead of stopping the program.
- The OLED is mounted sideways, so the picture is rotated in software.
- **Debugging:** the AHT10 at first appeared only now and then. I wrote an [I2C scanner](tools/i2c_scanner.cpp) that also reads the idle state of SDA/SCL and separates "no device" from bus errors. Its log pointed to an intermittent contact on the module's unsoldered header, not to the code: [debugging note](docs/test-notes/phase3-i2c-intermittent-contact.md).
- **Wiring as data:** the breadboard wiring is kept in [`docs/breadboard/layout.json`](docs/breadboard/layout.json), and a small local page draws it and checks for shorts, unpowered modules and strapping pins ([screenshot](docs/breadboard/screenshot-phase3.png)).

<br clear="right">

## Phase 4b: closed-loop light control (PI)

An LED shines on an LDR. The firmware keeps the light the LDR measures at a setpoint (30 / 50 / 70 %, chosen with the button or over serial) by dimming the LED with PWM.

```
setpoint ──► (+) ──► PI ──► lookup table ──► PWM ──► LED ~~light~~► LDR ──► ADC ─┐
              ▲ −                                                                │
              └──────────────────────── measured light % ◄───────────────────────┘
```

**How it works**
- **FreeRTOS tasks:** a control task runs every 50 ms with `vTaskDelayUntil` at the highest priority on its own core. Logging, input, the AHT10 and the OLED are separate, lower-priority tasks. Shared data and the I2C bus are protected by mutexes, and samples reach the log task through a queue, so slow serial output never delays the control loop.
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

## Repository layout

| Path | Contents |
|---|---|
| [`src/main.cpp`](src/main.cpp) | current firmware (Phase 4b closed loop) |
| [`tools/`](tools) | I2C scanner, open-loop sweep firmware, log plotter, breadboard layout server |
| [`docs/test-notes/`](docs/test-notes) | test write-ups, incl. [debugging an intermittent I2C contact](docs/test-notes/phase3-i2c-intermittent-contact.md) |
| [`docs/plots/`](docs/plots), [`docs/photos/`](docs/photos) | measured plots and photos of each phase |
| [`docs/breadboard/`](docs/breadboard) | wiring as data (`layout.json`) and a page that draws and checks it |
| [`warmup/`](warmup) | small C++ warm-up exercises from before the hardware arrived |

## Build

Open the folder in VS Code with PlatformIO and run **Upload**, then **Monitor** (115200 baud). The upload/monitor port in [`platformio.ini`](platformio.ini) is `COM8`; change it to match your board.
