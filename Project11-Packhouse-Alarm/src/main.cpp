// Project11 - Packhouse alarm: relay wiring self-test (env:selftest), driven by hand
// or by tools/relay-control.html (Chrome Web Serial). No network, no shared core.
//
// Nothing switches by itself. Type one command per line in a serial monitor at
// 115200 (any case):
//     r1 on | r1 off | all off | status
// The relay should click and light its red channel LED on "on". The board replies
// "relay1: ON" and so on after every command.

#include <Arduino.h>

// NodeMCU D1 = GPIO5: not a strapping or flash pin, and quiet at boot.
// Add a pin here for each extra relay channel wired (IN2 is spare).
static const uint8_t RELAY_PINS[] = {5};
static const int RELAY_COUNT = sizeof(RELAY_PINS) / sizeof(RELAY_PINS[0]);
// The black JQC-3FF-S-Z 2-channel board energises a channel when its IN is LOW.
static const bool RELAY_ACTIVE_LOW = true;

static bool relayOn[RELAY_COUNT];
static String inputLine;

static int levelFor(bool on) { return (on != RELAY_ACTIVE_LOW) ? HIGH : LOW; }

static void writeRelay(int i, bool on) {
  relayOn[i] = on;
  digitalWrite(RELAY_PINS[i], levelFor(on));
}

static void printRelay(int i) {
  Serial.printf("relay%d: %s\n", i + 1, relayOn[i] ? "ON" : "OFF");
}

static void handleCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (cmd.length() == 0) return;
  if (cmd == "status") {
    for (int i = 0; i < RELAY_COUNT; i++) printRelay(i);
    return;
  }
  if (cmd == "all off") {
    for (int i = 0; i < RELAY_COUNT; i++) {
      writeRelay(i, false);
      printRelay(i);
    }
    return;
  }
  // "r<N> on|off"
  if (cmd.length() >= 5 && cmd[0] == 'r') {
    int n = cmd.substring(1, 2).toInt();
    String action = cmd.substring(2);
    action.trim();
    if (n >= 1 && n <= RELAY_COUNT && (action == "on" || action == "off")) {
      writeRelay(n - 1, action == "on");
      printRelay(n - 1);
      return;
    }
  }
  Serial.print("Unknown command: ");
  Serial.println(cmd);
}

void setup() {
  // Released level first, THEN output: pinMode(OUTPUT) alone drives the pin LOW,
  // which would pull an active-low relay in until the next write.
  for (int i = 0; i < RELAY_COUNT; i++) {
    relayOn[i] = false;
    digitalWrite(RELAY_PINS[i], levelFor(false));
    pinMode(RELAY_PINS[i], OUTPUT);
  }
  Serial.begin(115200);
  delay(200);  // let the UART settle after the boot ROM's 74880 baud output
  Serial.println();
  Serial.println("Project11 packhouse alarm - relay self-test");
  Serial.println("Relay IN1 -> D1 (GPIO5). Commands: r1 on|off, all off, status");
  for (int i = 0; i < RELAY_COUNT; i++) printRelay(i);
}

void loop() {
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      handleCommand(inputLine);
      inputLine = "";
    } else if (inputLine.length() < 40) {
      inputLine += c;
    }
  }
}
