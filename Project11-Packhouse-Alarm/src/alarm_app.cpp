// Project11 - Packhouse alarm: the real firmware (env:alarm_app) on the shared core.
//
// Actuator: siren, relay channel 1, declared in the bootstrap claim so it
//           auto-registers on approval. The IoT module switches it by hand
//           (Controls) or from automations. Relay channel 2 is a spare.
// Sensor:   siren_state, the relay's commanded position as a `state` reading
//           (0/1). The claim must carry at least one canonical
//            sensor, and these report honestly what the outputs are doing.
//
// The relay starts released (siren silent) at boot, and stays as it was if Wi-Fi
// or the server drops. See PROJECT.md.

#include <Arduino.h>
#include <BBHIotFirmwareCore.h>

#define NODE_FIRMWARE_VERSION "packhouse-alarm-0.1.0"
#define NODE_SETUP_AP_PREFIX "ALARM-SETUP"
#define NODE_LOCATION_HINT "Packhouse"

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

struct AlarmChannel {
  const char* key;        // actuator_key the backend commands
  const char* stateKey;   // feedback sensor_key, distinct from the actuator key
  const char* name;
  uint8_t pin;
};
// NodeMCU D1 = GPIO5: not a strapping or flash pin, and quiet at boot (unlike
// D0/D3/D4/D8), so the relay never blips during a restart. A second output (e.g. a
// strobe on IN2) is one more line here, D2 = GPIO4.
static const AlarmChannel kChannels[] = {
    {"siren", "siren_state", "Siren", 5},  // D1 -> relay IN1
};
static const size_t kChannelCount = sizeof(kChannels) / sizeof(kChannels[0]);

// The black JQC-3FF-S-Z 2-channel board energises a channel when its IN is LOW.
static const bool RELAY_ACTIVE_LOW = true;

// Factory reset on the onboard FLASH button (D3 / GPIO0, hold 5 s).
static const int RESET_BUTTON_PIN = 0;

// Minimum gap between two relay CHANGES, as on the waterworks fan box: mains loads
// switching in the same instant left an ESP8266's radio deaf there (2026-11-18).
#ifndef RELAY_SWITCH_GAP_MS
#define RELAY_SWITCH_GAP_MS 500
#endif
static unsigned long lastRelayChangeMs = 0;
static bool relayChangedOnce = false;
static bool channelOn[kChannelCount] = {false};

static int levelFor(bool on) { return (on != RELAY_ACTIVE_LOW) ? HIGH : LOW; }

static void setChannel(size_t i, bool on) {
  if (i >= kChannelCount) return;
  bool changed = channelOn[i] != on;
  channelOn[i] = on;
  if (!changed) return;
  unsigned long since = millis() - lastRelayChangeMs;
  if (relayChangedOnce && since < RELAY_SWITCH_GAP_MS) {
    delay(RELAY_SWITCH_GAP_MS - since);
  }
  digitalWrite(kChannels[i].pin, levelFor(on));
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

// Drive every relay to "released" as early as possible. Called from setup() before
// the core starts, because the setup portal can block for minutes and the pins must
// not float or sit LOW meanwhile. Released level first, THEN output: pinMode(OUTPUT)
// alone drives the pin LOW, which pulls an active-low relay in.
static void releaseAllRelays() {
  for (size_t i = 0; i < kChannelCount; i++) {
    channelOn[i] = false;
    digitalWrite(kChannels[i].pin, levelFor(false));
    pinMode(kChannels[i].pin, OUTPUT);
  }
}

class RelayPositionSensorAdapter : public BbhSensorAdapter {
 public:
  void begin() override {}

  void describeSensors(BbhSensorDefinition* definitions, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kChannelCount && outCount < maxCount; i++) {
      definitions[outCount++] = {kChannels[i].stateKey, "relay_state", "state"};
    }
  }

  void readTelemetry(BbhTelemetryReading* readings, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kChannelCount && outCount < maxCount; i++) {
      readings[outCount++] = {kChannels[i].stateKey, channelOn[i] ? 1.0f : 0.0f, "state", true};
    }
  }
};

class AlarmActuatorAdapter : public BbhActuatorAdapter {
 public:
  void begin() override {
    releaseAllRelays();  // already done in setup(); repeated so begin() stands alone
    Serial.printf("Alarm: %u relay channel(s), all released\n", (unsigned)kChannelCount);
  }

  void describeActuators(BbhActuatorDefinition* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kChannelCount && outCount < maxCount; i++) {
      out[outCount++] = {kChannels[i].key, kChannels[i].name, "relay"};
    }
  }

  bool applyCommand(const char* actuatorKey, const char* command, const char* value) override {
    for (size_t i = 0; i < kChannelCount; i++) {
      if (strcmp(actuatorKey, kChannels[i].key) == 0) {
        setChannel(i, commandWantsOn(command, value));
        Serial.printf("%s -> %s\n", kChannels[i].key, channelOn[i] ? "ON" : "OFF");
        return true;
      }
    }
    return false;  // not one of ours: the core leaves the command open
  }

  void reportState(BbhActuatorState* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    for (size_t i = 0; i < kChannelCount && outCount < maxCount; i++) {
      out[outCount++] = {kChannels[i].key, channelOn[i] ? "on" : "off"};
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
        -1,  // blueLedPin: the NodeMCU's onboard LED is active-LOW, the core's are active-HIGH
        -1,  // redLedPin: none fitted
        RESET_BUTTON_PIN,  // hold 5 s to factory reset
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

static RelayPositionSensorAdapter sensorAdapter;
static AlarmActuatorAdapter actuatorAdapter;
static BbhIotFirmwareCore firmwareCore(kFirmwareConfig, sensorAdapter, actuatorAdapter);

void setup() {
  releaseAllRelays();
  // Say why we restarted, so field faults can be told apart on the serial log.
  Serial.begin(115200);
  delay(200);  // let the UART settle after the boot ROM's 74880 baud output
  Serial.printf("\n\nReset reason: %s\n", ESP.getResetReason().c_str());
  Serial.printf("Reset info: %s\n", ESP.getResetInfo().c_str());
  Serial.flush();  // the core re-runs Serial.begin(), which would cut this off mid-send
  firmwareCore.setup();
}

void loop() {
  firmwareCore.loop();
}
