// Warm-up: plain C++ on the PC, no hardware yet.
#include <cstdio>             // printf, the same function we'll use on the ESP32
#include "sensor_reading.h"

int main() {
    const float limitC = 30.0f;   // the "f" makes it a float, not a double

    // Fake readings, standing in for what the AHT10 will return later.
    SensorReading readings[] = {
        {22.5f, 41.0f, true},
        {31.2f, 38.5f, true},
        { 0.0f,  0.0f, false},    // a disconnected sensor
    };

    for (const SensorReading& r : readings) {
        if (!r.valid) {
            printf("Sensor fault: no data\n");
            continue;
        }
        printf("T=%.1f C  H=%.1f %%  %s\n",
               r.temperatureC, r.humidityPercent,
               isTooHot(r, limitC) ? "ALARM" : "ok");
    }
    return 0;
}
