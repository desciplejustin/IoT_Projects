// Project7 - Waterworks fans: the real firmware (env:fans_app) on the shared core.
//
// Sensor:    probe_1  DS18B20 temperature in C, reported at the portal's reading
//            interval like every other temperature node.
// Actuators: fan_1..fan_3, one relay channel each, declared in the bootstrap claim
//            so they auto-register on approval. The IoT module switches them, either
//            by hand (Controls) or by sensor_threshold automations on probe_1.
//
// The fans follow the backend: if Wi-Fi or the server is down they stay as they
// were, and they all start OFF after a reboot. See PROJECT.md.
//
// WITH_FANS=0 (env:temp_app on ESP32, env:temp8266_app on an ESP8266 NodeMCU) builds
// the same firmware as a temperature-only node: one DS18B20 on GPIO4, no actuators. Any number of boards can run it unchanged,
// because each one gets its identity from its own MAC address.

#ifndef FANS_BENCH
#define FANS_BENCH 0
#endif

#ifndef WITH_FANS
#define WITH_FANS 1
#endif

#if WITH_FANS
#define NODE_FIRMWARE_VERSION "waterworks-fans-1.3.0"
#define NODE_SETUP_AP_PREFIX "FANS-SETUP"
#define NODE_LOCATION_HINT "Waterworks"
#else
#define NODE_FIRMWARE_VERSION "temp-node-1.0.0"
#define NODE_SETUP_AP_PREFIX "TEMP-SETUP"
#define NODE_LOCATION_HINT ""
#endif

#if !FANS_BENCH

#include <Arduino.h>
#include <OneWire.h>
#include <DallasTemperature.h>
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
// Real values come from shared_libs/bbh_secrets.ini (gitignored); these committed
// defaults are non-secret placeholders only.
#ifndef BBH_LOCAL_USERNAME
#define BBH_LOCAL_USERNAME "admin"
#endif
#ifndef BBH_LOCAL_PASSWORD
#define BBH_LOCAL_PASSWORD "changeme"
#endif
#ifndef BBH_SETUP_AP_PASSWORD
#define BBH_SETUP_AP_PASSWORD "bbh-setup"
#endif

// ---- Pins (raw GPIO numbers) ----
// esp32dev: the board's P<n>/D<n> label == GPIO n.
// ESP8266 NodeMCU (env:temp8266_app): GPIO4 is the terminal labelled D2.
// DS18B20 data line, 4.7k pull-up to 3V3. A build can move it with
// -D ONE_WIRE_PIN_NUM=<gpio> (avoid 0/2/5/12/15 strapping, 6-11 flash, 34-39 input-only).
#ifndef ONE_WIRE_PIN_NUM
#define ONE_WIRE_PIN_NUM 4
#endif
static const uint8_t ONE_WIRE_PIN = ONE_WIRE_PIN_NUM;

#if defined(ARDUINO_ARCH_ESP8266)
// The NodeMCU's onboard LED (GPIO2) is active-LOW and the core drives LEDs
// active-HIGH, so it would read backwards: leave the core LED off.
static const int STATUS_LED_PIN = -1;
#else
static const int STATUS_LED_PIN = 2;  // esp32dev onboard LED, active-HIGH
#endif

struct FanChannel {
  const char* key;
  const char* name;
  uint8_t pin;
};
#if defined(ARDUINO_ARCH_ESP8266)
// NodeMCU: D5/D6/D7 = GPIO14/12/13. Not strapping or flash pins, and they stay quiet
// at boot (unlike D0/D3/D4/D8), so a relay never blips on during a restart.
static const FanChannel kFans[] = {
    {"fan_1", "Top Fan", 14},     // D5
    {"fan_2", "Middle Fan", 12},  // D6
    {"fan_3", "Bottom Fan", 13},  // D7
};
// Factory reset on the onboard FLASH button (D3 / GPIO0, hold 5 s). It must NOT be
// GPIO14 as on the ESP32: here that pin drives fan_1, and the core would read a fan
// held ON for 5 s as a long-press and wipe the device.
static const int RESET_BUTTON_PIN = 0;
#else
// Non-strapping, non-flash, output-capable pins (same as Project6's relays 1-3).
static const FanChannel kFans[] = {
    {"fan_1", "Fan 1", 16},
    {"fan_2", "Fan 2", 17},
    {"fan_3", "Fan 3", 18},
};
static const int RESET_BUTTON_PIN = 14;  // optional button to GND (internal pull-up)
#endif
static const size_t kFanCount = sizeof(kFans) / sizeof(kFans[0]);

// The black JQC-3FF-S-Z relay boards energise a channel when its input is LOW.
static const bool RELAY_ACTIVE_LOW = true;

// FAN_RUNS_WHEN_RELAY_RELEASED=1: the fan is wired so it RUNS while its relay is
// released (normally-closed contact) and stops when the relay pulls in. "on" in the
// app then means "relay released". Side effect, wanted for cooling fans: with the
// controller unpowered or restarting, every relay is released and every fan runs.
#ifndef FAN_RUNS_WHEN_RELAY_RELEASED
#define FAN_RUNS_WHEN_RELAY_RELEASED 0
#endif

static OneWire oneWire(ONE_WIRE_PIN);
static DallasTemperature ds18b20(&oneWire);
static bool fanOn[kFanCount] = {false};

// Minimum gap between two relay CHANGES. Several mains fans switching in the same
// instant made enough noise to leave the ESP8266 Wi-Fi radio deaf (2026-11-18);
// spacing them out spreads the inrush. Small enough to feel instant in the app.
#ifndef RELAY_SWITCH_GAP_MS
#define RELAY_SWITCH_GAP_MS 500
#endif
static unsigned long lastRelayChangeMs = 0;
static bool relayChangedOnce = false;

static void setFan(size_t i, bool on) {
  if (i >= kFanCount) return;
  fanOn[i] = on;
  bool energise = FAN_RUNS_WHEN_RELAY_RELEASED ? !on : on;
  int level = (RELAY_ACTIVE_LOW ? !energise : energise) ? HIGH : LOW;
  if (digitalRead(kFans[i].pin) == level && relayChangedOnce) return;  // no change
  unsigned long since = millis() - lastRelayChangeMs;
  if (relayChangedOnce && since < RELAY_SWITCH_GAP_MS) {
    delay(RELAY_SWITCH_GAP_MS - since);
  }
  digitalWrite(kFans[i].pin, level);
  lastRelayChangeMs = millis();
  relayChangedOnce = true;
}

// `on`/`off` are the norm; `set` treats a truthy value as ON so a generic switch
// control still works. Anything else means OFF.
static bool commandWantsOn(const char* command, const char* value) {
  if (strcmp(command, "on") == 0) return true;
  if (strcmp(command, "off") == 0) return false;
  if (strcmp(command, "set") == 0) {
    return value != nullptr &&
           (strcmp(value, "on") == 0 || strcmp(value, "1") == 0 || strcmp(value, "true") == 0);
  }
  return false;
}

// ---- Probes ----
// TEMP_PROBE_COUNT DS18B20s share the one bus and the one 4.7k pull-up (default 1).
// Pin each probe to its ROM code (-D PROBE_1_ROM=\"28...\", 16 hex digits) so that
// probe_N stays the same physical probe when another one is added: bus order
// follows the ROM codes, so a new probe can take index 0. An unpinned probe falls
// back to bus order (index N-1), which is the old single-probe behaviour.
#ifndef TEMP_PROBE_COUNT
#define TEMP_PROBE_COUNT 1
#endif
#ifndef PROBE_1_ROM
#define PROBE_1_ROM ""
#endif
#ifndef PROBE_2_ROM
#define PROBE_2_ROM ""
#endif
static_assert(TEMP_PROBE_COUNT >= 1 && TEMP_PROBE_COUNT <= 2, "TEMP_PROBE_COUNT must be 1 or 2");
static const char* const kProbeKeys[] = {"probe_1", "probe_2"};
static const char* const kProbeRoms[] = {PROBE_1_ROM, PROBE_2_ROM};
static DeviceAddress probeAddr[2];
static bool probePinned[2] = {false, false};

static bool parseRom(const char* hex, DeviceAddress out) {
  if (hex == nullptr || strlen(hex) != 16) return false;
  for (uint8_t i = 0; i < 8; i++) {
    char byteText[3] = {hex[2 * i], hex[2 * i + 1], 0};
    char* end = nullptr;
    long value = strtol(byteText, &end, 16);
    if (end == nullptr || *end != '\0') return false;
    out[i] = (uint8_t)value;
  }
  return true;
}

class RoomTempSensorAdapter : public BbhSensorAdapter {
 public:
  void begin() override {
    ds18b20.begin();
    uint8_t found = ds18b20.getDeviceCount();
    Serial.printf("DS18B20 detected: %u (configured probes: %u)\n", (unsigned)found,
                  (unsigned)TEMP_PROBE_COUNT);
    for (uint8_t i = 0; i < found; i++) {
      DeviceAddress addr;
      if (!ds18b20.getAddress(addr, i)) continue;
      Serial.print("  on bus: ROM ");
      for (uint8_t b = 0; b < 8; b++) Serial.printf("%02X", addr[b]);
      Serial.println();
    }
    for (uint8_t p = 0; p < TEMP_PROBE_COUNT; p++) {
      probePinned[p] = parseRom(kProbeRoms[p], probeAddr[p]);
      Serial.printf("  %s -> %s\n", kProbeKeys[p],
                    probePinned[p] ? kProbeRoms[p] : "bus order (not pinned)");
    }
    if (found < TEMP_PROBE_COUNT) {
      Serial.printf("Warning: fewer DS18B20s than configured on GPIO%u (check wiring and the 4.7k pull-up).\n",
                    (unsigned)ONE_WIRE_PIN);
    }
  }

  void describeSensors(BbhSensorDefinition* definitions, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (uint8_t p = 0; p < TEMP_PROBE_COUNT && outCount < maxCount; p++) {
      definitions[outCount++] = {kProbeKeys[p], "temperature", "C"};
    }
  }

  void readTelemetry(BbhTelemetryReading* readings, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    ds18b20.requestTemperatures();
    for (uint8_t p = 0; p < TEMP_PROBE_COUNT && outCount < maxCount; p++) {
      float celsius = probePinned[p] ? ds18b20.getTempC(probeAddr[p]) : ds18b20.getTempCByIndex(p);
      readings[outCount++] = {kProbeKeys[p], celsius, "C", celsius != DEVICE_DISCONNECTED_C};
    }
  }
};

class FanActuatorAdapter : public BbhActuatorAdapter {
 public:
  void begin() override {
    for (size_t i = 0; i < kFanCount; i++) {
      pinMode(kFans[i].pin, OUTPUT);
      setFan(i, false);  // every fan OFF at boot
    }
    Serial.printf("Fans: %u relay channels\n", (unsigned)kFanCount);
  }

  void describeActuators(BbhActuatorDefinition* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kFanCount && outCount < maxCount; i++) {
      // "relay": the backend has no "fan" type (switch/relay/valve/dimmer only).
      out[outCount++] = {kFans[i].key, kFans[i].name, "relay"};
    }
  }

  bool applyCommand(const char* actuatorKey, const char* command, const char* value) override {
    for (size_t i = 0; i < kFanCount; i++) {
      if (strcmp(actuatorKey, kFans[i].key) == 0) {
        setFan(i, commandWantsOn(command, value));
        Serial.printf("%s -> %s\n", kFans[i].key, fanOn[i] ? "ON" : "OFF");
        return true;
      }
    }
    return false;  // not one of ours: the core leaves the command open
  }

  void reportState(BbhActuatorState* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kFanCount && outCount < maxCount; i++) {
      out[outCount++] = {kFans[i].key, fanOn[i] ? "on" : "off"};
    }
  }
};

const BbhFirmwareCoreConfig kFirmwareConfig = {
    NODE_FIRMWARE_VERSION,
    NODE_SETUP_AP_PREFIX,
    {
        BBH_BOOTSTRAP_BROKER_HOST,
        BBH_BOOTSTRAP_BROKER_PORT,
        BBH_BOOTSTRAP_USERNAME,
        BBH_BOOTSTRAP_PASSWORD,
        BBH_BOOTSTRAP_CLIENT_ID,
        BBH_BOOTSTRAP_CLAIM_TOPIC,
        BBH_BOOTSTRAP_REPLY_PREFIX,
        NODE_LOCATION_HINT,
    },
    {
        BBH_LOCAL_USERNAME,
        BBH_LOCAL_PASSWORD,
        BBH_SETUP_AP_PASSWORD,
    },
    {
        STATUS_LED_PIN,  // blueLedPin: onboard LED, lit when Wi-Fi and MQTT are healthy
        -1,  // redLedPin: none fitted
        RESET_BUTTON_PIN,  // resetButtonPin: hold 5 s to factory reset (see pin map)
    },
    {
        60000UL,  // telemetryIntervalMs: unused by the core (portal "Reading interval")
        60000UL,  // statusIntervalMs
        45000UL,  // wifiConnectTimeoutMs (room for a slow DHCP lease)
        5000UL,   // mqttRetryMs
        30000UL,  // bootstrapClaimIntervalMs
        5000UL,   // resetHoldMs
        250UL,    // redBlinkMs
    },
};

static RoomTempSensorAdapter sensorAdapter;
#if WITH_FANS
static FanActuatorAdapter actuatorAdapter;
static BbhIotFirmwareCore firmwareCore(kFirmwareConfig, sensorAdapter, actuatorAdapter);
#else
static BbhIotFirmwareCore firmwareCore(kFirmwareConfig, sensorAdapter);
#endif

void setup() {
#if defined(ARDUINO_ARCH_ESP8266)
  // Say why we restarted, so field faults can be told apart on the serial log:
  // "Power On" (supply dropped or replugged), "External System" (RST pin, also a
  // serial port opening), "Hardware/Software Watchdog" or "Exception" (firmware).
  Serial.begin(115200);
  delay(200);  // let the UART settle after the boot ROM's 74880 baud output
  Serial.printf("\n\nReset reason: %s\n", ESP.getResetReason().c_str());
  Serial.printf("Reset info: %s\n", ESP.getResetInfo().c_str());
  Serial.flush();  // the core re-runs Serial.begin(), which would cut this off mid-send
#endif
  firmwareCore.setup();
}

void loop() {
  firmwareCore.loop();
}

#endif  // !FANS_BENCH
