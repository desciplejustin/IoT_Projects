0#include <Arduino.h>
#include <Wire.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

const int PIN = 23;
const int PROBE_PIN = 5;

OneWire oneWire(PROBE_PIN);
DallasTemperature sensors(&oneWire);
Adafruit_SSD1306 display(128, 64, &Wire, -1);

bool ledOn = false;

void setup() {
    Serial.begin(115200);
    pinMode(PIN, OUTPUT);
    sensors.begin();
    display.begin(SSD1306_SWITCHCAPVCC, 0x3C);
    display.setTextColor(SSD1306_WHITE);
    Wire.beginTransmission(0x3C);
bool found = Wire.endTransmission() == 0;
Serial.println(found ? "OLED found" : "OLED NOT found");

}

void loop() {
    sensors.requestTemperatures();
    float tempC = sensors.getTempCByIndex(0);

    display.clearDisplay();
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("Temperature");
    display.setTextSize(3);
    display.setCursor(0, 24);
    display.print(tempC, 1);
    display.print(" C");
    display.display();

    Serial.println(tempC);

    ledOn = !ledOn;
    digitalWrite(PIN, ledOn);
    delay(250);
}
