// Phase 1: first contact. Blink the onboard RGB LED and print to the PC.
#include <Arduino.h>

// The RGB LED is a WS2812 "smart" LED on GPIO 48 (printed next to it on the board).
// It isn't a plain on/off LED: it receives colour data over one wire.
const int RGB_PIN = 48;
const int BRIGHTNESS = 20;   // out of 255; the LED is painfully bright at full power

// setup() runs once after every power-up or reset.
void setup() {
    Serial.begin(115200);    // start the serial link to the PC at 115200 bits/s
    delay(500);              // give the Serial Monitor a moment to connect
    Serial.println("hello from ESP32-S3");
}

// loop() runs again and again, forever.
void loop() {
    neopixelWrite(RGB_PIN, BRIGHTNESS, 0, 0);   // red
    Serial.println("red");
    delay(500);                                 // wait 500 ms

    neopixelWrite(RGB_PIN, 0, BRIGHTNESS, 0);   // green
    Serial.println("green");
    delay(500);

    neopixelWrite(RGB_PIN, 0, 0, 0);            // off
    Serial.printf("off, uptime %lu ms\n", millis());
    delay(500);
}
