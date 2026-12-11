// Project7 — HR Siren
//
// A one-relay siren driver on an ESP8266 NodeMCU. The backend triggers it over the
// shared BBH wire contract (CONTRACT.md -> Actuator control). The single relay is
// exposed as SIX actuators — one per siren pattern — and each is ONE-SHOT: an `on`
// command runs that pattern for its total duration, then the relay drops out and
// the actuator reports `off` again by itself. No `off` command is needed (but one
// cancels a running pattern immediately).
//
//   siren_a : 3 s on / 2 s off, 10 s total   (on 0-3 s, 5-8 s)
//   siren_b : 2 s on / 1 s off, 10 s total   (on 0-2 s, 3-5 s, 6-8 s, 9-10 s)
//   siren_c : 1 s on / 1 s off, 10 s total
//   siren_d : 0.5 s on / 0.5 s off, 10 s total
//   siren_e : continuous, 10 s
//   siren_f : single 3 s blast
//
// All patterns share the one relay, so only one runs at a time: triggering one
// while another is running replaces it; re-triggering the running one restarts it.
//
// Onboarding needs >=1 canonical sensor, so the board also reports `siren_active`
// (unit `state`, 1 = a pattern is running). See PROJECT.md.

#include <Arduino.h>

#ifndef SELFTEST_ONLY
#define SELFTEST_ONLY 0
#endif

// ---------------------------------------------------------------------------
// Output pin + polarity
// ---------------------------------------------------------------------------
// NodeMCU D1 = GPIO5: not a strapping pin, safe to drive a relay from.
static const uint8_t RELAY_PIN = 5;  // D1

// true  = relay energises when the pin is driven LOW (most opto-isolated modules)
// false = relay energises when the pin is driven HIGH (transistor-driven modules)
// If the siren sounds at boot / the sense is inverted, flip this. Verify with the
// hrsiren_selftest env BEFORE connecting the siren.
static const bool RELAY_ACTIVE_LOW = true;  // confirmed on the fitted relay board

struct SirenPattern {
  const char* key;
  const char* name;
  unsigned long onMs;
  unsigned long offMs;
  unsigned long totalMs;
};
static const SirenPattern kPatterns[] = {
    {"siren_a", "Siren A (3s on / 2s off, 10s)", 3000UL, 2000UL, 10000UL},
    {"siren_b", "Siren B (2s on / 1s off, 10s)", 2000UL, 1000UL, 10000UL},
    {"siren_c", "Siren C (1s on / 1s off, 10s)", 1000UL, 1000UL, 10000UL},
    {"siren_d", "Siren D (0.5s on / 0.5s off, 10s)", 500UL, 500UL, 10000UL},
    {"siren_e", "Siren E (continuous 10s)", 10000UL, 0UL, 10000UL},
    {"siren_f", "Siren F (single 3s blast)", 3000UL, 0UL, 3000UL},
};
// To add another option: append a row (max 8 — the core's kMaxActuators). offMs = 0
// means solid ON for totalMs. A new key only registers on the backend at claim time,
// so an already-onboarded device must be re-bootstrapped to pick it up.
static const size_t kPatternCount = sizeof(kPatterns) / sizeof(kPatterns[0]);

// ---------------------------------------------------------------------------
// SirenOutput — owns the relay + the running pattern. Plain class (no core
// dependency) so the self-test env and the full firmware share it. tick() must be
// called every loop(); it never blocks.
// ---------------------------------------------------------------------------
class SirenOutput {
 public:
  void begin() {
    active_ = -1;
    // Latch the OFF level before enabling the output so the relay can't glitch on.
    digitalWrite(RELAY_PIN, levelFor(false));
    pinMode(RELAY_PIN, OUTPUT);
    drive(false);
  }

  // Start (or restart) pattern `index`, replacing whatever is running.
  void start(size_t index) {
    if (index >= kPatternCount) return;
    active_ = (int)index;
    startedAt_ = millis();
    drive(true);  // every pattern begins with an ON phase
  }

  void stop() {
    active_ = -1;
    drive(false);
  }

  // Returns true on the tick where a pattern finishes by itself (auto-off).
  bool tick() {
    if (active_ < 0) return false;
    const SirenPattern& p = kPatterns[active_];
    unsigned long elapsed = millis() - startedAt_;
    if (elapsed >= p.totalMs) {
      stop();
      return true;
    }
    drive((elapsed % (p.onMs + p.offMs)) < p.onMs);
    return false;
  }

  int activePattern() const { return active_; }  // -1 = idle
  bool relayOn() const { return relayOn_; }

 private:
  static uint8_t levelFor(bool on) { return (RELAY_ACTIVE_LOW ? !on : on) ? HIGH : LOW; }

  void drive(bool on) {
    relayOn_ = on;
    digitalWrite(RELAY_PIN, levelFor(on));
  }

  int active_ = -1;
  unsigned long startedAt_ = 0;
  bool relayOn_ = false;
};

SirenOutput siren;

#if SELFTEST_ONLY

// Wiring-verification mode: runs each pattern in turn with a 3 s pause between.
// Confirms relay wiring + polarity + cadence before onboarding the device.
static size_t nextPattern = 0;
static unsigned long idleSince = 0;

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("Project7 HR Siren - output self-test (relay on D1/GPIO5)");
  siren.begin();
  idleSince = millis();
}

void loop() {
  static bool lastRelay = false;
  if (siren.tick()) {
    Serial.println("pattern complete -> relay OFF");
    idleSince = millis();
  }
  if (siren.relayOn() != lastRelay) {
    lastRelay = siren.relayOn();
    Serial.printf("  [%lu ms] relay %s\n", millis(), lastRelay ? "ON" : "OFF");
  }
  if (siren.activePattern() < 0 && millis() - idleSince >= 3000UL) {
    Serial.printf("starting %s: %s\n", kPatterns[nextPattern].key, kPatterns[nextPattern].name);
    siren.start(nextPattern);
    nextPattern = (nextPattern + 1) % kPatternCount;
  }
}

#else

#include <BBHIotFirmwareCore.h>

#ifndef BBH_BOOTSTRAP_USERNAME
#define BBH_BOOTSTRAP_USERNAME ""
#endif
#ifndef BBH_BOOTSTRAP_PASSWORD
#define BBH_BOOTSTRAP_PASSWORD ""
#endif
#ifndef BBH_BOOTSTRAP_CLIENT_ID
#define BBH_BOOTSTRAP_CLIENT_ID "bbh-iot-bootstrap"
#endif

// Local diagnostics dashboard + setup-AP credentials. Real values come from
// shared_libs/bbh_secrets.ini (gitignored); these are non-secret placeholders.
#ifndef BBH_LOCAL_USERNAME
#define BBH_LOCAL_USERNAME "admin"
#endif
#ifndef BBH_LOCAL_PASSWORD
#define BBH_LOCAL_PASSWORD "changeme"
#endif
#ifndef BBH_SETUP_AP_PASSWORD
#define BBH_SETUP_AP_PASSWORD "bbh-setup"
#endif

// `on`/`off` are the norm; `set` treats a truthy value as ON so a generic switch
// control still works. Anything else is treated as OFF (fail-quiet for a siren).
static bool commandWantsOn(const char* command, const char* value) {
  if (strcmp(command, "on") == 0) return true;
  if (strcmp(command, "off") == 0) return false;
  if (strcmp(command, "set") == 0) {
    return value != nullptr &&
           (strcmp(value, "on") == 0 || strcmp(value, "1") == 0 || strcmp(value, "true") == 0);
  }
  return false;
}

// Actuator adapter: declares the two one-shot siren patterns, starts/cancels them
// on command, and flags a state change when a pattern ends by itself so the core
// re-publishes {topic_base}/state and the backend sees the actuator go back `off`.
class SirenActuatorAdapter : public BbhActuatorAdapter {
 public:
  void begin() override {
    siren.begin();
    Serial.printf("HR Siren: relay on GPIO%u, %u patterns\n", (unsigned)RELAY_PIN,
                  (unsigned)kPatternCount);
  }

  void describeActuators(BbhActuatorDefinition* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kPatternCount && outCount < maxCount; i++) {
      out[outCount++] = {kPatterns[i].key, kPatterns[i].name, "relay"};
    }
  }

  bool applyCommand(const char* actuatorKey, const char* command, const char* value) override {
    for (size_t i = 0; i < kPatternCount; i++) {
      if (strcmp(actuatorKey, kPatterns[i].key) != 0) continue;
      if (commandWantsOn(command, value)) {
        siren.start(i);
      } else if (siren.activePattern() == (int)i) {
        siren.stop();  // `off` only cancels its own pattern
      }
      return true;
    }
    return false;  // unknown key
  }

  void reportState(BbhActuatorState* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kPatternCount && outCount < maxCount; i++) {
      out[outCount++] = {kPatterns[i].key, siren.activePattern() == (int)i ? "on" : "off"};
    }
  }

  void tick() override {
    if (siren.tick()) {
      stateChanged_ = true;  // pattern finished -> auto-off needs reporting
    }
    if (siren.relayOn() != lastRelay_) {  // serial trace of every relay edge
      lastRelay_ = siren.relayOn();
      Serial.printf("[%lu ms] relay %s\n", millis(), lastRelay_ ? "ON" : "OFF");
    }
  }

  // Bench trigger (serial): start pattern `i` exactly as a backend `on` would,
  // or stop with i >= kPatternCount. State is reported like any other change.
  void benchTrigger(size_t i) {
    if (i < kPatternCount) {
      Serial.printf("Bench trigger: %s\n", kPatterns[i].key);
      siren.start(i);
    } else {
      Serial.println("Bench trigger: stop");
      siren.stop();
    }
    stateChanged_ = true;
  }

  bool consumeStateChanged() override {
    bool changed = stateChanged_;
    stateChanged_ = false;
    return changed;
  }

 private:
  bool stateChanged_ = false;
  bool lastRelay_ = false;
};

// Sensor adapter: one discrete `state` sensor — 1 while a pattern is running.
// Satisfies the claim's >=1-canonical-sensor gate. Sampled at the telemetry
// interval, so it will usually read 0; the actuator state topic is the live view.
class SirenStateSensorAdapter : public BbhSensorAdapter {
 public:
  void begin() override {}

  void describeSensors(BbhSensorDefinition* definitions, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    if (maxCount > 0) {
      definitions[outCount++] = {"siren_active", "siren_feedback", "state"};
    }
  }

  void readTelemetry(BbhTelemetryReading* readings, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    if (maxCount > 0) {
      readings[outCount++] = {"siren_active", siren.activePattern() >= 0 ? 1.0f : 0.0f, "state",
                              true};
    }
  }
};

const BbhFirmwareCoreConfig kFirmwareConfig = {
    "hr-siren-1.0.0",
    "HRSIREN-SETUP",
    {
        BBH_BOOTSTRAP_BROKER_HOST,
        BBH_BOOTSTRAP_BROKER_PORT,
        BBH_BOOTSTRAP_USERNAME,
        BBH_BOOTSTRAP_PASSWORD,
        BBH_BOOTSTRAP_CLIENT_ID,
        BBH_BOOTSTRAP_CLAIM_TOPIC,
        BBH_BOOTSTRAP_REPLY_PREFIX,
        "HR",
    },
    {
        BBH_LOCAL_USERNAME,
        BBH_LOCAL_PASSWORD,
        BBH_SETUP_AP_PASSWORD,
    },
    {
        // Same NodeMCU support pins as Project5: discrete status LEDs on free
        // non-strapping GPIOs (optional — harmless if not wired), factory reset on
        // the onboard FLASH button (GPIO0, only read at runtime).
        13,  // blueLedPin  (D7)
        16,  // redLedPin   (D0)
        0,   // resetButtonPin (D3 / FLASH)
    },
    {
        // NOTE: telemetryIntervalMs is UNUSED by the core — real cadence is the
        // portal "Reading interval (minutes)" (default 5). Left to fill the struct.
        60000UL,  // telemetryIntervalMs (unused)
        60000UL,  // statusIntervalMs
        20000UL,  // wifiConnectTimeoutMs
        5000UL,   // mqttRetryMs
        30000UL,  // bootstrapClaimIntervalMs
        5000UL,   // resetHoldMs (long-press to factory reset)
        250UL,    // redBlinkMs
    },
};

SirenStateSensorAdapter sensorAdapter;
SirenActuatorAdapter actuatorAdapter;
BbhIotFirmwareCore firmwareCore(kFirmwareConfig, sensorAdapter, actuatorAdapter);

void setup() {
  firmwareCore.setup();
  // Why did we (re)boot? "External System" = reset button/serial, "Power On" after
  // a supply dip, "Exception"/"Software Watchdog" = firmware crash.
  Serial.printf("Reset reason: %s\n", ESP.getResetReason().c_str());
}

// Bench test over the serial monitor (115200): send 'a'..'f' to run that pattern
// without the backend, '0' to stop. Lets a pattern be tested with WiFi/MQTT live.
static void pollBenchSerial() {
  while (Serial.available() > 0) {
    int c = Serial.read();
    if (c >= 'a' && c < (int)('a' + kPatternCount)) {
      actuatorAdapter.benchTrigger((size_t)(c - 'a'));
    } else if (c == '0') {
      actuatorAdapter.benchTrigger(kPatternCount);
    }
  }
}

void loop() {
  pollBenchSerial();
  firmwareCore.loop();  // also ticks the siren pattern
}

#endif
