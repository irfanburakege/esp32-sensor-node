// Phase 3, step 3: read the AHT10 (0x38) and show it on the SSD1306 OLED (0x3C).
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>         // drawing: text, lines, shapes
#include <Adafruit_SSD1306.h>    // talks to the SSD1306 display chip
#include <Adafruit_AHTX0.h>     // talks to the AHT10 temperature/humidity sensor

const int I2C_SDA = 8;
const int I2C_SCL = 9;
const uint8_t OLED_ADDRESS = 0x3C;
const int BUTTON_PIN = 7;
const unsigned long SENSOR_PERIOD_MS = 1000;   // read the sensor once per second

// 128 x 64 pixels; -1 = the module has no reset pin.
Adafruit_SSD1306 display(128, 64, &Wire, -1);
Adafruit_AHTX0 aht;

// Latest sensor values, kept between loop() runs so the screen can redraw them.
float temperatureC = NAN;     // NAN = "no valid reading yet"
float humidityPct = NAN;
unsigned long lastSensorRead = 0;

bool oledFound() {
    Wire.beginTransmission(OLED_ADDRESS);
    return Wire.endTransmission() == 0;      // 0 = the display answered (ACK)
}

void readSensor() {
    sensors_event_t humidity, temp;          // the library fills these two in
    if (aht.getEvent(&humidity, &temp)) {
        temperatureC = temp.temperature;
        humidityPct = humidity.relative_humidity;
        Serial.printf("T=%.1f C  RH=%.1f %%\n", temperatureC, humidityPct);
    } else {
        temperatureC = NAN;                  // show "--" instead of a stale value
        humidityPct = NAN;
        Serial.println("AHT10 read failed");
    }
}

void setup() {
    Serial.begin(115200);
    delay(500);
    pinMode(BUTTON_PIN, INPUT_PULLUP);
    Wire.begin(I2C_SDA, I2C_SCL);            // must come before any device uses the bus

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

    // Without the sensor we can still run: the screen shows "--" and Serial says why.
    if (!aht.begin(&Wire)) {
        Serial.println("AHT10 not found at 0x38: check wiring");
    }

    // The module sits sideways on the breadboard, so rotate the picture 90 degrees.
    // If the text appears upside down, change 1 to 3.
    display.setRotation(1);       // now 64 px wide, 128 px tall: 10 characters per line at size 1
    display.setTextWrap(false);   // cut off overlong text instead of spilling onto the next line
    Serial.println("Phase 3: OLED + AHT10 ready");
}

void loop() {
    // Read the sensor only once per second, but keep redrawing the screen every 200 ms
    // so the button still reacts quickly. millis() = milliseconds since power-on.
    if (millis() - lastSensorRead >= SENSOR_PERIOD_MS) {
        lastSensorRead = millis();
        readSensor();
    }

    // The library draws into a buffer in the ESP32's RAM first;
    // display.display() then sends the whole picture over I2C in one go.
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    display.setTextSize(1);                  // 6 x 8 pixels per character
    display.setCursor(0, 0);
    display.println("temp");
    display.setTextSize(2);
    if (isnan(temperatureC)) display.println("--");
    else display.printf("%.1fC\n", temperatureC);

    display.setTextSize(1);
    display.setCursor(0, 40);
    display.println("humidity");
    display.setTextSize(2);
    if (isnan(humidityPct)) display.println("--");
    else display.printf("%.0f%%\n", humidityPct);

    display.setTextSize(1);
    display.setCursor(0, 80);
    display.printf("up %lus\n", millis() / 1000);
    display.println(digitalRead(BUTTON_PIN) == LOW ? "button ON" : "button off");

    display.display();
    delay(200);
}
