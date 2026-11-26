// Phase 4b, step 1: measure the light loop "open loop" (no controller yet).
// To use: copy this over src/main.cpp and upload.
// The LED on GPIO 5 is dimmed with PWM; the LDR on GPIO 4 measures how much of its light arrives.
// At start-up we sweep the LED 0..100 % and print the LDR voltage for each step (the "static
// characteristic"). The 0 % and 100 % readings become the calibration for light 0..100 %.
// The AHT10 + OLED from Phase 3 keep working.
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>         // drawing: text, lines, shapes
#include <Adafruit_SSD1306.h>    // talks to the SSD1306 display chip
#include <Adafruit_AHTX0.h>     // talks to the AHT10 temperature/humidity sensor

const int I2C_SDA = 8;
const int I2C_SCL = 9;
const uint8_t OLED_ADDRESS = 0x3C;
const int BUTTON_PIN = 7;
const int LED_PIN = 5;           // actuator: LED + 220 Ω, dimmed with PWM
const int LDR_PIN = 4;           // sensor: LDR / 10 kΩ divider, ADC1 channel 3

const uint32_t PWM_FREQ_HZ = 5000;   // far faster than the eye or the LDR can follow
const uint8_t PWM_BITS = 10;         // duty 0..1023
const int PWM_MAX = (1 << PWM_BITS) - 1;
const int LDR_SAMPLES = 16;          // average this many ADC readings to smooth out noise
const unsigned long LDR_SETTLE_MS = 400;     // the LDR needs time to react after a light change
const unsigned long SENSOR_PERIOD_MS = 1000; // AHT10 once per second
const unsigned long LOG_PERIOD_MS = 250;     // LDR line on serial 4x per second
const unsigned long SCREEN_PERIOD_MS = 200;  // redraw the OLED 5x per second

const int LED_STEPS[] = {0, 25, 50, 75, 100};    // the button cycles through these (%)
const int LED_STEP_COUNT = sizeof(LED_STEPS) / sizeof(LED_STEPS[0]);

// 128 x 64 pixels; -1 = the module has no reset pin.
Adafruit_SSD1306 display(128, 64, &Wire, -1);
Adafruit_AHTX0 aht;

// Latest values, kept between loop() runs so the screen can redraw them.
float temperatureC = NAN;     // NAN = "no valid reading yet"
float humidityPct = NAN;
int ledPct = 0;               // what we tell the LED (0..100 %)
int ledStep = 0;              // index into LED_STEPS
uint32_t ldrMv = 0;           // latest LDR voltage in millivolts
uint32_t darkMv = 0;          // calibration: LDR voltage with the LED off
uint32_t brightMv = 0;        // calibration: LDR voltage with the LED fully on

unsigned long lastSensorRead = 0, lastLog = 0, lastScreen = 0;
bool lastButtonDown = false;

bool oledFound() {
    Wire.beginTransmission(OLED_ADDRESS);
    return Wire.endTransmission() == 0;      // 0 = the display answered (ACK)
}

void readSensor() {
    sensors_event_t humidity, temp;          // the library fills these two in
    if (aht.getEvent(&humidity, &temp)) {
        temperatureC = temp.temperature;
        humidityPct = humidity.relative_humidity;
    } else {
        temperatureC = NAN;                  // show "--" instead of a stale value
        humidityPct = NAN;
        Serial.println("# AHT10 read failed");
    }
}

void setLed(int pct) {
    ledPct = constrain(pct, 0, 100);
    ledcWrite(LED_PIN, ledPct * PWM_MAX / 100);   // % -> duty 0..1023
}

// Average several readings: one ADC reading jumps by tens of mV, the average is steady.
uint32_t readLdrMv() {
    uint32_t sum = 0;
    for (int i = 0; i < LDR_SAMPLES; i++) sum += analogReadMilliVolts(LDR_PIN);
    return sum / LDR_SAMPLES;
}

// 0 % = as dark as with the LED off, 100 % = as bright as with the LED fully on.
float lightPct() {
    if (brightMv <= darkMv + 50) return NAN;     // calibration failed: LED doesn't reach the LDR
    float pct = 100.0f * ((float)ldrMv - darkMv) / (brightMv - darkMv);
    return constrain(pct, 0.0f, 100.0f);
}

// Step the LED 0, 10, ... 100 % and record what the LDR sees: the open-loop curve.
void sweepAndCalibrate() {
    Serial.println("# sweep: led_pct,ldr_mv");
    for (int pct = 0; pct <= 100; pct += 10) {
        setLed(pct);
        delay(LDR_SETTLE_MS);
        ldrMv = readLdrMv();
        Serial.printf("%d,%lu\n", pct, (unsigned long)ldrMv);
        if (pct == 0) darkMv = ldrMv;
        if (pct == 100) brightMv = ldrMv;
    }
    Serial.printf("# calibration: dark=%lu mV  bright=%lu mV\n", (unsigned long)darkMv, (unsigned long)brightMv);
    if (brightMv <= darkMv + 50) Serial.println("# WARNING: LED barely changes the LDR. Point them at each other / check wiring.");
    setLed(LED_STEPS[ledStep]);
}

void drawScreen() {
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
    display.setCursor(0, 32);
    display.println("humidity");
    display.setTextSize(2);
    if (isnan(humidityPct)) display.println("--");
    else display.printf("%.0f%%\n", humidityPct);

    display.setTextSize(1);
    display.setCursor(0, 72);
    display.printf("LED %d%%\n", ledPct);
    float light = lightPct();
    display.println("light");
    display.setTextSize(2);
    if (isnan(light)) display.println("--");
    else display.printf("%.0f%%\n", light);
    display.setTextSize(1);
    display.printf("%lumV\n", (unsigned long)ldrMv);

    display.display();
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
        Serial.println("# AHT10 not found at 0x38: check wiring");
    }

    // The module sits sideways on the breadboard, so rotate the picture 90 degrees.
    display.setRotation(1);       // now 64 px wide, 128 px tall: 10 characters per line at size 1
    display.setTextWrap(false);   // cut off overlong text instead of spilling onto the next line

    ledcAttach(LED_PIN, PWM_FREQ_HZ, PWM_BITS);       // GPIO 5 becomes a PWM output
    analogSetPinAttenuation(LDR_PIN, ADC_11db);       // measure the full 0..~3.1 V range

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.println("calibrating");
    display.println("keep the");
    display.println("light");
    display.println("steady...");
    display.display();
    sweepAndCalibrate();

    Serial.println("# Phase 4b open loop ready. Button = next LED step.");
    Serial.println("# time_ms,led_pct,ldr_mv,light_pct");
}

void loop() {
    unsigned long now = millis();            // milliseconds since power-on

    // Button: act on the moment it goes down (an "edge"), not while it is held.
    bool down = digitalRead(BUTTON_PIN) == LOW;
    if (down && !lastButtonDown) {
        ledStep = (ledStep + 1) % LED_STEP_COUNT;
        setLed(LED_STEPS[ledStep]);
    }
    lastButtonDown = down;

    ldrMv = readLdrMv();

    if (now - lastLog >= LOG_PERIOD_MS) {
        lastLog = now;
        float light = lightPct();
        Serial.printf("%lu,%d,%lu,%.1f\n", now, ledPct, (unsigned long)ldrMv, isnan(light) ? -1.0f : light);
    }
    if (now - lastSensorRead >= SENSOR_PERIOD_MS) {
        lastSensorRead = now;
        readSensor();
    }
    if (now - lastScreen >= SCREEN_PERIOD_MS) {
        lastScreen = now;
        drawScreen();                        // ~0.1 s over I2C, so only 5x per second
    }
    delay(20);                               // also acts as a simple button debounce
}
