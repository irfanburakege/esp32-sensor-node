// The .cpp file *defines* what the header declared.
#include "sensor_reading.h"

// `const SensorReading&` passes a reference instead of a copy (cheaper),
// and `const` promises the function won't change it.
bool isTooHot(const SensorReading& reading, float limitC) {
    // An invalid reading must never trigger a false alarm.
    if (!reading.valid) {
        return false;
    }
    return reading.temperatureC > limitC;
}
