// Phase 3, step 2: show text on the SSD1306 OLED (I2C address 0x3C).
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>        // drawing: text, lines, shapes
#include <Adafruit_SSD1306.h>    // talks to the SSD1306 display chip

const int I2C_SDA = 8;
const int I2C_SCL = 9;
const uint8_t OLED_ADDRESS = 0x3C;
const int BUTTON_PIN = 7;

// 128 x 64 pixels; -1 = the module has no reset pin.
Adafruit_SSD1306 display(128, 64, &Wire, -1);

bool oledFound() {
    Wire.beginTransmission(OLED_ADDRESS);
    return Wire.endTransmission() == 0;      // 0 = the display answered (ACK)
}

void setup() {
    Serial.begin(115200);
    delay(500);
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    Wire.begin(I2C_SDA, I2C_SCL);

    // display.begin() only reserves memory; it doesn't check the display is there.
    // So check for the ACK ourselves first and stop with a clear message if it's missing.
    // The last argument (false) stops the library from restarting I2C on its default
    // pins, which would undo our Wire.begin(8, 9).
    if (!oledFound() || !display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, true, false)) {
        Serial.println("OLED not found at 0x3C: check wiring");
        while (true) {
            delay(1000);                     // nothing useful to do without a display
        }
    }

    // The module sits sideways on the breadboard, so rotate the picture 90 degrees.
    // If the text appears upside down, change 1 to 3.
    display.setRotation(1);       // now 64 px wide, 128 px tall: 10 characters per line at size 1
    display.setTextWrap(false);   // cut off overlong text instead of spilling onto the next line
    Serial.println("Phase 3: OLED ready");
}

void loop() {
    // The library draws into a buffer in the ESP32's RAM first;
    // display.display() then sends the whole picture over I2C in one go.
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    display.setTextSize(1);                  // 6 x 8 pixels per character
    display.setCursor(0, 0);
    display.println("ESP32-S3");
    display.println("sensor");

    display.setCursor(0, 32);
    display.println("uptime");
    display.setTextSize(2);                  // twice as large
    display.printf("%lus\n", millis() / 1000);

    display.setTextSize(1);
    display.setCursor(0, 72);
    display.println(digitalRead(BUTTON_PIN) == LOW ? "button ON" : "button off");

    display.display();
    delay(200);
}
