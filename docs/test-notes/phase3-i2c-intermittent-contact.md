# Phase 3 — I2C intermittent contact on the AHT10

**Date:** 2026-10-29
**Status:** root cause found; fix (soldering the header) pending

## Setup

- ESP32-S3 N8R2, I2C controller on SDA = GPIO 8, SCL = GPIO 9, standard 100 kHz.
- AHT10 module (address 0x38) powered from the 3.3 V rail; its on-board resistors pull SDA and SCL up.
- The module's 4-pin header was **not soldered**: the header sat in the breadboard and the module rested on it.
- Firmware: I2C scanner that probes addresses 0x01–0x77 every few seconds.

## Symptom

The first scans reported `0 device(s)`, then 0x38 appeared only occasionally while the module was moved.

## Diagnostic added

Before each scan the firmware releases the bus (`Wire.end()`, pins set to plain `INPUT` without the
internal pull-up) and reads both lines. An idle I2C line must read **HIGH** through the module's pull-ups:
LOW means the line is not connected to the module, the module is unpowered, or a device holds the line down.

The scan also separates `endTransmission()` results: `0` = ACK (device present), `2` = address NACK
(normal, nobody there), anything else counted as a bus error (`5` = timeout).

## Evidence (excerpt from the serial log)

```
lines idle: SDA=HIGH SCL=LOW
scan done: 0 device(s)

lines idle: SDA=HIGH SCL=HIGH
  device found at 0x38
scan done: 1 device(s)

lines idle: SDA=HIGH SCL=HIGH
scan done: 0 device(s), 21 bus error(s), last code 5

lines idle: SDA=LOW SCL=LOW
  device found at 0x01
  device found at 0x03
  ...
  device found at 0x4B
scan done: 14 device(s)

lines idle: SDA=HIGH SCL=HIGH
  device found at 0x46
  ...
  device found at 0x5E
scan done: 19 device(s), 4 bus error(s), last code 5
```

## Interpretation

| Observation | Meaning |
|---|---|
| SDA mostly HIGH, SCL toggling HIGH/LOW between scans | The SCL pin of the module makes contact only part of the time; without contact, nothing pulls SCL up. |
| 0x38 found only in some scans | The scan succeeds only while all four pins happen to touch. |
| Bus errors with code 5 (timeout) | A line dropped LOW mid-scan and stayed there, so transfers timed out. |
| Many "devices" at random addresses (0x01, 0x46, 0x6B, …) | **Phantom ACKs.** A device acknowledges by pulling SDA LOW during the ACK bit; a line that drops LOW because of lost contact looks identical to an ACK. |
| SDA=LOW and SCL=LOW together | The module lost contact entirely, possibly including power. |

## Root cause

Unsoldered header: the module's pins touch the header only mechanically, so contact on SCL (and at times
all pins) is intermittent. Wiring and firmware are correct — 0x38 is detected whenever contact is good.

## Fix and next steps

- Solder the headers on both AHT10 modules.
- Re-run the scanner: expect `SDA=HIGH SCL=HIGH` and exactly one device, 0x38, on every scan.
- Do not develop the AHT10 driver until the bus is stable; with a flaky bus, software and hardware faults
  are indistinguishable.

## Lessons

- An I2C scanner result of "0 devices" does not say *why*; checking idle line levels separates power and
  wiring problems from protocol problems.
- Treat unexpected extra addresses as a signal-integrity problem, not as real devices.
- The same checks (idle levels, error codes, consistent ACK at the expected address) are the basis for the
  sensor-fault detection planned in Phase 6.
