// Project7 - Waterworks fans.
//
// FANS_BENCH=1 (env:bench): the USB-serial bench test below, read and clicked by
//   tools/temperature-monitor.html. No network.
// FANS_BENCH=0 (env:fans_app): the real firmware on the shared core. Reports the
//   DS18B20 temperature to the broker and exposes three fans as actuators that
//   IoT-module controls and automations switch. See PROJECT.md.

#ifndef FANS_BENCH
#define FANS_BENCH 0
#endif

#if FANS_BENCH

// Project7 bench test: one DS18B20 temperature sensor + two fan relays, over USB serial.
//
// Prints a reading every 2 s in the same shape as Project1's scan mode, so
// tools/temperature-monitor.html can chart it:
//     Sensor 0 temp C: 24.62
// and the fans' state after every reading and every change:
//     Fan 1: OFF
//
// Commands (one per line, any case): "fan1 on", "fan1 off", "fan2 on", "fan2 off", "all off".
// There is no automatic switching yet; that is the MQTT firmware's job.

#include <Arduino.h>
#include <OneWire.h>
#include <DallasTemperature.h>

const int ONE_WIRE_PIN = 4;
const int RELAY_PINS[] = {16, 17};
const int RELAY_COUNT = sizeof(RELAY_PINS) / sizeof(RELAY_PINS[0]);
// The black 2-channel relay boards switch a relay ON when their input is pulled LOW.
const bool RELAY_ACTIVE_LOW = true;

const unsigned long READ_EVERY_MS = 2000;
const unsigned long CONVERSION_MS = 800; // 12-bit DS18B20 conversion takes up to 750 ms

OneWire oneWire(ONE_WIRE_PIN);
DallasTemperature ds18b20(&oneWire);

bool relayOn[RELAY_COUNT];
unsigned long lastRequestAt = 0;
bool conversionPending = false;
String inputLine;

void writeRelay(int i, bool on) {
  relayOn[i] = on;
  digitalWrite(RELAY_PINS[i], (on != RELAY_ACTIVE_LOW) ? HIGH : LOW);
}

void printFan(int i) {
  Serial.printf("Fan %d: %s\n", i + 1, relayOn[i] ? "ON" : "OFF");
}

void handleCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (cmd.length() == 0) return;
  if (cmd == "all off") {
    for (int i = 0; i < RELAY_COUNT; i++) {
      writeRelay(i, false);
      printFan(i);
    }
    return;
  }
  // "fan<N> on|off"
  if (cmd.startsWith("fan") && cmd.length() >= 6) {
    int n = cmd.substring(3, 4).toInt();
    String action = cmd.substring(4);
    action.trim();
    if (n >= 1 && n <= RELAY_COUNT && (action == "on" || action == "off")) {
      writeRelay(n - 1, action == "on");
      printFan(n - 1);
      return;
    }
  }
  Serial.print("Unknown command: ");
  Serial.println(cmd);
}

void setup() {
  Serial.begin(115200);
  for (int i = 0; i < RELAY_COUNT; i++) {
    pinMode(RELAY_PINS[i], OUTPUT);
    writeRelay(i, false);
  }
  delay(300);
  Serial.println();
  Serial.println("Project7 waterworks fans - bench test");
  ds18b20.begin();
  ds18b20.setWaitForConversion(false);
  Serial.print("DS18B20 detected: ");
  Serial.println(ds18b20.getDeviceCount());
  for (int i = 0; i < RELAY_COUNT; i++) printFan(i);
}

void loop() {
  // Commands from the page (or a serial monitor).
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      handleCommand(inputLine);
      inputLine = "";
    } else if (inputLine.length() < 40) {
      inputLine += c;
    }
  }

  // Temperature without blocking, so a command is answered straight away.
  unsigned long now = millis();
  if (!conversionPending && now - lastRequestAt >= READ_EVERY_MS) {
    ds18b20.requestTemperatures();
    lastRequestAt = now;
    conversionPending = true;
  }
  if (conversionPending && now - lastRequestAt >= CONVERSION_MS) {
    conversionPending = false;
    float t = ds18b20.getTempCByIndex(0);
    Serial.printf("Sensor 0 temp C: %.2f\n", t);
    for (int i = 0; i < RELAY_COUNT; i++) printFan(i);
    Serial.println("---");
  }
}

#endif  // FANS_BENCH (the real firmware lives in fans_app.cpp)
