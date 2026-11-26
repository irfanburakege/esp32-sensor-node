# Phase 4b: closed-loop light control (PI)

**Goal:** keep the light that an LDR measures at a chosen setpoint by dimming an LED, and show with measurements that the feedback loop works.

## Setup

| Part                                                         | Pin / value                          | Role                       |
| ------------------------------------------------------------ | ------------------------------------ | -------------------------- |
| Red LED + 220 Ω                                             | GPIO 5, LEDC PWM 5 kHz, 10 bit       | actuator                   |
| LDR + 10 kΩ divider (3V3 → LDR → GPIO 4 → 10 kΩ → GND) | GPIO 4 (ADC1_CH3), 11 dB attenuation | sensor                     |
| Button                                                       | GPIO 7                               | setpoint 30 / 50 / 70 %    |
| OLED SSD1306                                                 | I2C GPIO 8/9                         | shows setpoint, light, LED |

The LDR faces the LED; a hand over both keeps room light changes small.

![Closed loop running: setpoint 50 %, light 50 %, LED 10 %, mode PI](../photos/phase4b-closed-loop-oled.jpg)

**Firmware:** a FreeRTOS control task runs every 50 ms (`vTaskDelayUntil`): it averages 16 ADC readings, turns them into light 0–100 % with the start-up calibration, runs the PI controller and sets the PWM. Log, input, sensor and display are separate, lower-priority tasks. Each sample is printed as `time_ms,setpoint,measurement,output` and plotted with `tools/plot_log.py`.

**Controller:** PI, `Kp = 0.2`, `Ki = 4.0 /s`, output clamped to 0–100 %, anti-windup by conditional integration.

## Step 0: open-loop measurement and the lookup table

Start-up sweep (LED 0 → 100 % in 10 % steps, 400 ms each), run of 2026-11-26 12:37:

| LED %   | 0    | 10   | 20   | 30   | 40   | 50   | 60   | 70   | 80   | 90   | 100  |
| ------- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ---- | ---- |
| LDR mV  | 1028 | 1760 | 2061 | 2236 | 2356 | 2447 | 2515 | 2575 | 2621 | 2660 | 2692 |
| light % | 0    | 44   | 62   | 73   | 80   | 85   | 89   | 93   | 96   | 98   | 100  |

First closed-loop try (no lookup table, `Kp = 0.5`, `Ki = 1.5`): 50 % worked, 70 % took ~2.5 s, 30 % oscillated between ~10 % and ~70 % every 50 ms.

The LED → light curve is very uneven: the first 10 % of LED power already gives 44 % of the light, while the last 50 % only adds 15 %. A controller with one fixed gain pushes the LED by the same amount everywhere, so near 30 % (the steep part) each push was far too strong and the light bounced up and down, and near 70 % (the flat part) the same push barely changed anything, so it was slow. The fix: the controller now decides how much *light* it wants, and a lookup table built from the start-up sweep translates that into the LED % that produces it (interpolating between the two nearest sweep points). Seen from the controller, the system is now roughly linear, so one set of gains works at every setpoint.

## Test 1: step response

![Test 1](../plots/phase4b-test1-step-response.png)

| Step       | Settling time (±3 %) | Overshoot  | Steady-state error |
| ---------- | --------------------- | ---------- | ------------------ |
| 50 → 70 % | 0.50 s                | 0.4 %      | 0.0 %              |
| 70 → 30 % | 0.80 s                | 0.3–1.6 % | 0.0 %              |
| 30 → 50 % | 0.55 s                | 0.9 %      | 0.0 %              |

The controller reaches every setpoint (30, 50 and 70 %) quickly and accurately: it settles within ±3 % in 0.5–0.85 s, overshoots by less than 2 % and has no steady-state error. This is a good result because the light follows each step smoothly, without oscillation, and then stays on the setpoint.

## Test 2: disturbance rejection (phone flashlight)

![Test 2](../plots/phase4b-test2-disturbance.png)

1. **~7.5 s:** the flashlight added light, so the measurement rose above 50 %. The controller reacted by dimming the LED (≈12 % → 4 %), which brought the light back to the setpoint: this is disturbance rejection.
2. **12–15 s:** the flashlight alone was brighter than the setpoint (~94 %). The LED was already fully off, so the controller had nothing left to reduce: the actuator was in **saturation** at 0 %. The LED can only add light, never remove it.
3. **~30 s:** while the flashlight was on, the integral term had lowered the LED to almost 0 %. When the flashlight went off, the light dropped below 50 % and the integral term needed about 2 s to build the LED back up (the LDR also reacts with a small delay), so the light dipped to ~37 % before recovering.

## Test 3: P only vs PI

![Test 3](../plots/phase4b-test3-p-vs-pi.png)

Setpoint 50 %. P only: light settles at ~18 % (steady-state error ~32 %). Back to PI: 50 % again within ~1 s.

**Prediction:** nothing would change, because at 50 % the error is zero and the P term would not need to push.
**Result:** with P only, the light dropped to ~18 % and stayed there; switching back to PI returned it to 50 % in about 1 s.
**Why:** a P controller only pushes while there is an error (push = Kp × error). If the light stayed at 50 %, the push would be zero and the LED would turn off, so the light falls until the error is large enough to keep the LED on: it stays stuck at that error (steady-state error). The I term keeps a running sum of past errors; when the error reaches zero, that sum keeps the LED at the right level, so PI removes the steady-state error.

## Limitations

- The LED can only add light: any disturbance brighter than the setpoint saturates the actuator at 0 %.
- The LED → light curve is strongly non-linear; the 11-point table is coarse at the low end (LED 0–10 % covers 0–44 % light).
- The calibration is only valid while the hand / room light stays as it was at start-up.
- The ESP32 ADC is itself non-linear near the ends of its range; `analogReadMilliVolts` corrects only part of that.
