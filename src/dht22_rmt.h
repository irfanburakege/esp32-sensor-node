// DHT22 (AM2302) driver written from the datasheet, using the ESP32's RMT peripheral.
//
// The DHT22 answers on one wire with 40 bits; each bit is a ~50 us LOW followed by a HIGH that is
// ~26 us long for a 0 and ~70 us long for a 1. Library drivers time those pulses by polling the pin
// with interrupts switched off, which on the ESP32 can trip the interrupt watchdog. Here the RMT
// hardware records the length of every pulse by itself (1 tick = 1 us), so the CPU never has to
// switch interrupts off: it only starts the conversation and reads the recorded durations afterwards.
#pragma once
#include <Arduino.h>

enum class Dht22Status {
    Ok,
    NoResponse,   // the sensor never pulled the line low after our start signal (wiring/power?)
    BadFrame,     // a response came, but the pulses didn't look like 40 valid bits (noise, loose wire)
    Checksum,     // 40 bits arrived, but byte 5 isn't the sum of bytes 1..4 (a bit got flipped)
};

struct Dht22Reading {
    Dht22Status status = Dht22Status::BadFrame;
    float temperatureC = NAN;
    float humidityPct = NAN;
    uint8_t bytes[5] = {};        // raw frame: humidity hi/lo, temperature hi/lo, checksum
    uint16_t responseLowUs = 0;   // the sensor's "I'm here" pulses (datasheet: ~80 us each)
    uint16_t responseHighUs = 0;
    uint16_t bitHighUs[40] = {};  // measured HIGH length of every data bit (~26 us = 0, ~70 us = 1)
    int bitsReceived = 0;
    uint32_t durationUs = 0;      // how long the whole read took, start signal included
    int rawPulses = 0;            // "black box": how many LOW/HIGH stretches the RMT recorded
    uint8_t rawLevel[8] = {};     // ...and the first 8 of them (level + length), for failures
    uint16_t rawUs[8] = {};
};

bool dht22Begin(int pin);                       // set up the RMT channel; call once in setup()
Dht22Reading dht22Read();                       // one full conversation, ~6 ms; at most every 2 s
const char *dht22StatusText(Dht22Status s);
void dht22PrintFrame(const Dht22Reading &r);    // pulse lengths + bits + bytes, for learning/debugging
