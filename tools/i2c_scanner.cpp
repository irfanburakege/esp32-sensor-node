// I2C scanner (diagnostic tool from Phase 3). Lists every device that answers on the I2C bus.
// Not built by default: to use it, copy this file over src/main.cpp and upload.
#include <Arduino.h>
#include <Wire.h>            // Arduino's I2C library

const int I2C_SDA = 8;       // data line
const int I2C_SCL = 9;       // clock line

void setup() {
    Serial.begin(115200);
    delay(500);

    // Start the ESP32 as the I2C controller on our chosen pins.
    Wire.begin(I2C_SDA, I2C_SCL);
    Serial.println("Phase 3: I2C scanner (expect 0x38 for the AHT10)");
}

// Diagnostic: an idle I2C line must be HIGH, held up by the module's pull-up resistors.
// We release the pins (plain input, no internal pull-up) and read them.
// LOW or random means the module isn't powered, the wire isn't connected,
// or a device is stuck holding the line down.
void checkBusLines() {
    Wire.end();
    pinMode(I2C_SDA, INPUT);
    pinMode(I2C_SCL, INPUT);
    delay(5);
    Serial.printf("lines idle: SDA=%s SCL=%s\n",
                  digitalRead(I2C_SDA) ? "HIGH" : "LOW",
                  digitalRead(I2C_SCL) ? "HIGH" : "LOW");
    Wire.begin(I2C_SDA, I2C_SCL);
}

void loop() {
    checkBusLines();
    int found = 0;
    int errors = 0;          // results other than "answered" (0) or "nobody there" (2)
    uint8_t lastError = 0;

    // 7-bit I2C addresses run from 0x00 to 0x7F; 0x00 and 0x78-0x7F are reserved.
    for (uint8_t address = 1; address < 0x78; address++) {
        Wire.beginTransmission(address);         // send the address on the bus
        uint8_t result = Wire.endTransmission(); // 0 = a device answered (ACK)

        if (result == 0) {
            Serial.printf("  device found at 0x%02X\n", address);
            found++;
        } else if (result != 2) {                // 2 = no device at this address (normal)
            errors++;                            // e.g. 5 = timeout: the bus is stuck or broken
            lastError = result;
        }
    }

    Serial.printf("scan done: %d device(s)", found);
    if (errors > 0) {
        Serial.printf(", %d bus error(s), last code %u", errors, lastError);
    }
    Serial.println("\n");
    delay(2500);             // scan again every 2.5 s, so you can plug things in and watch
}
