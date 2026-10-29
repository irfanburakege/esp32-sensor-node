// Phase 2, step 3: read a button and mirror it on the LED.
#include <Arduino.h>

const int LED_PIN = 5;
const int BUTTON_PIN = 7;    // the fault-injection button in the final pin map

bool lastPressed = false;    // remembers the previous reading, to print only changes

void setup() {
    Serial.begin(115200);
    delay(500);

    pinMode(LED_PIN, OUTPUT);

    // INPUT_PULLUP connects an internal resistor from the pin to 3.3 V.
    // Released: the pin reads HIGH. Pressed: the button connects it to GND, so it reads LOW.
    // Without a pull-up the pin would "float" and read random values.
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    Serial.println("Phase 2: press the button to light the LED");
}

void loop() {
    bool pressed = (digitalRead(BUTTON_PIN) == LOW);   // LOW means pressed (pull-up logic)

    digitalWrite(LED_PIN, pressed ? HIGH : LOW);

    if (pressed != lastPressed) {
        Serial.println(pressed ? "button pressed" : "button released");
        lastPressed = pressed;
    }

    // A button's metal contacts bounce for a few ms when pressed.
    // Reading every 20 ms is slow enough to skip that bouncing.
    delay(20);
}
