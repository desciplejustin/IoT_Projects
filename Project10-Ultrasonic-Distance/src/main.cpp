// HY-SRF05 distance + two buzzers, all driven over USB serial (115200).
//
// Buzzer 1: self-drive (fixed 2.8 kHz beeper, PKB5-3A0) -> plain on/off.
// Buzzer 2: passive (needs a tone)                      -> on = tone at the set pitch.
//
// Commands (one per line)           Replies
//   buzz1 on | buzz1 off            buzzer1: on|off
//   buzz2 on | buzz2 off            buzzer2: on|off (<hz> Hz)
//   pitch <hz>   (50..10000)        pitch: <hz> Hz   (retunes buzzer 2 if it is on)
//   scale                           scale: playing / scale: done (buzzer 2)
//   note <hz> <ms>                  (silent) one song note on buzzer 2; hz 0 = rest
//   status                          both buzzer lines
// Also prints "distance: X cm" or "no echo" twice a second.
#include <Arduino.h>

// NodeMCU ESP8266 defaults; the ESP32 env overrides these with GPIO numbers.
#ifndef TRIG_PIN_NUM
#define TRIG_PIN_NUM D5     // GPIO14
#endif
#ifndef ECHO_PIN_NUM
#define ECHO_PIN_NUM D6     // GPIO12, through the 1k / 2k divider
#endif
#ifndef BUZZER1_PIN_NUM
#define BUZZER1_PIN_NUM D7  // GPIO13
#endif
#ifndef BUZZER2_PIN_NUM
#define BUZZER2_PIN_NUM D1  // GPIO5
#endif

static const uint8_t TRIG_PIN = TRIG_PIN_NUM;
static const uint8_t ECHO_PIN = ECHO_PIN_NUM;
static const uint8_t BUZZER1_PIN = BUZZER1_PIN_NUM;
static const uint8_t BUZZER2_PIN = BUZZER2_PIN_NUM;

static bool buzzer1On = false;
static bool buzzer2On = false;
static unsigned int pitchHz = 2000;
static String cmd;

static void reportBuzzer1() { Serial.printf("buzzer1: %s\n", buzzer1On ? "on" : "off"); }
static void reportBuzzer2() {
  if (buzzer2On) Serial.printf("buzzer2: on (%u Hz)\n", pitchHz);
  else Serial.println("buzzer2: off");
}

static void setBuzzer1(bool on) {
  buzzer1On = on;
  digitalWrite(BUZZER1_PIN, on ? HIGH : LOW);
  reportBuzzer1();
}

static void setBuzzer2(bool on) {
  buzzer2On = on;
  if (on) {
    tone(BUZZER2_PIN, pitchHz);
  } else {
    noTone(BUZZER2_PIN);
    digitalWrite(BUZZER2_PIN, LOW);
  }
  reportBuzzer2();
}

static void playScale() {
  static const unsigned int notes[] = {262, 294, 330, 349, 392, 440, 494, 523};  // C4..C5
  Serial.println("scale: playing");
  for (unsigned int hz : notes) {
    tone(BUZZER2_PIN, hz);
    delay(250);
  }
  // Leave buzzer 2 as it was before the scale.
  setBuzzer2(buzzer2On);
  Serial.println("scale: done");
}

static void runCommand(String c) {
  c.trim();
  c.toLowerCase();
  if (c == "buzz1 on") setBuzzer1(true);
  else if (c == "buzz1 off") setBuzzer1(false);
  else if (c == "buzz2 on") setBuzzer2(true);
  else if (c == "buzz2 off") setBuzzer2(false);
  else if (c == "scale") playScale();
  else if (c.startsWith("note ")) {
    // Song notes come from the web page, which does the timing; the board just
    // sounds each one for its length so a late serial line can't hold a note on.
    int sp = c.indexOf(' ', 5);
    long hz = c.substring(5, sp < 0 ? c.length() : sp).toInt();
    long ms = sp < 0 ? 200 : c.substring(sp + 1).toInt();
    if (ms < 1 || ms > 5000) ms = 200;
    if (hz >= 50 && hz <= 10000) {
      tone(BUZZER2_PIN, (unsigned int)hz, (unsigned long)ms);
    } else {
      noTone(BUZZER2_PIN);
      digitalWrite(BUZZER2_PIN, LOW);
    }
  }
  else if (c.startsWith("pitch ")) {
    long hz = c.substring(6).toInt();
    if (hz < 50 || hz > 10000) {
      Serial.println("pitch: out of range (50..10000)");
      return;
    }
    pitchHz = (unsigned int)hz;
    if (buzzer2On) tone(BUZZER2_PIN, pitchHz);
    Serial.printf("pitch: %u Hz\n", pitchHz);
  } else if (c == "status") {
    reportBuzzer1();
    reportBuzzer2();
  } else if (c.length()) {
    Serial.printf("unknown command: %s\n", c.c_str());
  }
}

static void readCommands() {
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == '\n' || ch == '\r') {
      runCommand(cmd);
      cmd = "";
    } else if (cmd.length() < 32) {
      cmd += ch;
    }
  }
}

void setup() {
  pinMode(BUZZER1_PIN, OUTPUT);
  digitalWrite(BUZZER1_PIN, LOW);  // both silent at power-up
  pinMode(BUZZER2_PIN, OUTPUT);
  digitalWrite(BUZZER2_PIN, LOW);
  Serial.begin(115200);
  delay(200);
  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);
  Serial.println();
  Serial.printf("Distance + buzzers: trig GPIO%u, echo GPIO%u, buzzer1 GPIO%u, buzzer2 GPIO%u\n",
                TRIG_PIN, ECHO_PIN, BUZZER1_PIN, BUZZER2_PIN);
  reportBuzzer1();
  reportBuzzer2();
}

void loop() {
  readCommands();
  static unsigned long lastPing = 0;
  if (millis() - lastPing < 500) return;
  lastPing = millis();

  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(4);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(12);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long us = pulseIn(ECHO_PIN, HIGH, 30000UL);  // 30 ms ~ 5 m
  if (us == 0) Serial.println("no echo");
  else Serial.printf("distance: %.1f cm  (echo %lu us)\n", us / 58.0, us);
}
