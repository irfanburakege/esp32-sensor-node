// A header file only *declares* things: it tells other files what exists.
// #pragma once stops the compiler from reading this file twice.
#pragma once

// A struct groups related values into one type.
// Later, the sensor task will put one of these into a FreeRTOS queue.
struct SensorReading {
    float temperatureC;
    float humidityPercent;
    bool  valid;          // false when the sensor didn't answer
};

// Declaration only; the body lives in sensor_reading.cpp.
bool isTooHot(const SensorReading& reading, float limitC);
