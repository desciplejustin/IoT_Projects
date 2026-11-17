// Project10 chime_app — a passive buzzer the IoT module plays tunes on when
// chosen notifications arrive (IoT Automations -> trigger "Notification
// arrives", action "Play a tune").
//
//   buzzer  passive piezo via ~220R (ESP32 GPIO22 / NodeMCU D1): plays the NOTES
//
// Commands (backend actuator_command on {topic_base}/command):
//   on / off      hold the buzzer on (a 2 kHz tone) or silence it
//   set on|off    same, for scenes/links that send `set`
//   play <rtttl>  play a tune once; momentary, so reported state stays "off"
//
// The tune player is non-blocking (driven from tick() every loop), so MQTT and
// the local status page keep running while it plays. A tune is capped at
// kMaxNotes notes and kMaxTuneMs, so a bad paste cannot sound forever. The core
// drops a `play` that arrives more than a minute late (after an outage).
//
// Setup Wi-Fi network: CHIME-SETUP-...

#include <Arduino.h>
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
#ifndef BBH_LOCAL_USERNAME
#define BBH_LOCAL_USERNAME "admin"
#endif
#ifndef BBH_LOCAL_PASSWORD
#define BBH_LOCAL_PASSWORD "changeme"
#endif
#ifndef BBH_SETUP_AP_PASSWORD
#define BBH_SETUP_AP_PASSWORD "bbh-setup"
#endif

#ifndef BUZZER_PIN_NUM
#define BUZZER_PIN_NUM 22
#endif

#if defined(ARDUINO_ARCH_ESP8266)
// NodeMCU: the onboard LED (GPIO2) is active-LOW, which the core's LED would
// read backwards, so leave it off; FLASH (GPIO0) is the factory-reset button.
static const int STATUS_LED_PIN = -1;
static const int RESET_BUTTON_PIN = 0;
#else
static const int STATUS_LED_PIN = 2;     // esp32dev onboard LED, lit when healthy
static const int RESET_BUTTON_PIN = 14;  // optional button to GND; hold 5 s = factory reset
#endif

// ---------------------------------------------------------------------------
// RTTTL: "name:d=4,o=5,b=120:8c6,p,e.,..." -> a list of {hz, ms}
// ---------------------------------------------------------------------------

struct Note {
  uint16_t hz;  // 0 = rest
  uint16_t ms;
};

static const size_t kMaxNotes = 256;
static const unsigned long kMaxTuneMs = 60000UL;
static const uint16_t kHoldHz = 2000;  // passive buzzer pitch for a plain "on"

// Parse into out[]; returns the note count (0 = unreadable). Lenient like the
// phone players were: unknown tokens are skipped, missing settings use defaults.
static size_t parseRtttl(const char* text, Note* out, size_t maxNotes) {
  if (text == nullptr) return 0;
  const char* settings = strchr(text, ':');
  const char* notes = settings ? strchr(settings + 1, ':') : nullptr;
  if (settings == nullptr) {
    notes = text;  // bare notes
    settings = nullptr;
  } else if (notes == nullptr) {
    notes = settings + 1;  // "settings:notes" with the name lost
    settings = text;
  } else {
    settings = settings + 1;
    notes = notes + 1;
  }

  int defDur = 4, defOct = 6, bpm = 63;
  if (settings != nullptr) {
    for (const char* p = settings; *p && *p != ':'; ++p) {
      char k = tolower(*p);
      if ((k == 'd' || k == 'o' || k == 'b') && p[1] == '=') {
        int v = atoi(p + 2);
        if (v > 0) {
          if (k == 'd') defDur = v;
          if (k == 'o') defOct = v;
          if (k == 'b') bpm = v;
        }
      }
    }
  }
  if (bpm < 10) bpm = 10;
  const unsigned long wholeMs = 240000UL / (unsigned long)bpm;
  static const int8_t kSemi[] = {9, 11, 0, 2, 4, 5, 7};  // a b c d e f g

  size_t n = 0;
  unsigned long total = 0;
  const char* p = notes;
  while (*p && n < maxNotes) {
    while (*p == ' ' || *p == ',') ++p;
    if (!*p) break;
    int dur = 0;
    while (isdigit((unsigned char)*p)) dur = dur * 10 + (*p++ - '0');
    if (dur <= 0) dur = defDur;
    char letter = tolower(*p);
    if (!((letter >= 'a' && letter <= 'h') || letter == 'p')) {  // junk: skip to next comma
      while (*p && *p != ',') ++p;
      continue;
    }
    ++p;
    bool sharp = false, dotted = false;
    int octave = defOct;
    if (*p == '#') { sharp = true; ++p; }
    if (*p == '.') { dotted = true; ++p; }
    if (isdigit((unsigned char)*p)) octave = *p++ - '0';
    if (*p == '.') { dotted = true; ++p; }
    while (*p && *p != ',') ++p;  // ignore anything else in this token

    unsigned long ms = wholeMs / (unsigned long)dur;
    if (dotted) ms += ms / 2;
    if (ms > 4000) ms = 4000;
    uint16_t hz = 0;
    if (letter != 'p') {
      int semi = (letter == 'h' ? 11 : kSemi[letter - 'a']) + (sharp ? 1 : 0);
      hz = (uint16_t)lroundf(440.0f * powf(2.0f, (semi - 9) / 12.0f + (octave - 4)));
    }
    if (total + ms > kMaxTuneMs) break;
    total += ms;
    out[n++] = {hz, (uint16_t)ms};
  }
  return n;
}

// ---------------------------------------------------------------------------
// One buzzer: held on/off, or playing a tune from tick()
// ---------------------------------------------------------------------------

class Buzzer {
 public:
  Buzzer(int pin, bool passive) : pin_(pin), passive_(passive) {}

  void begin() {
    pinMode(pin_, OUTPUT);
    silence();
  }

  void hold(bool on) {
    playing_ = false;
    held_ = on;
    if (on) sound(kHoldHz);
    else silence();
  }

  bool play(const char* rtttl) {
    count_ = parseRtttl(rtttl, notes_, kMaxNotes);
    if (count_ == 0) return false;
    held_ = false;
    playing_ = true;
    index_ = 0;
    startNote();
    return true;
  }

  void tick() {
    if (!playing_) return;
    unsigned long elapsed = millis() - noteStart_;
    const Note& note = notes_[index_];
    // Sound for 90% of the note, then a short gap so repeated notes stay distinct.
    if (gapPending_ && elapsed >= (unsigned long)note.ms * 9 / 10) {
      silence();
      gapPending_ = false;
    }
    if (elapsed >= note.ms) {
      if (++index_ >= count_) {
        playing_ = false;
        silence();
        return;
      }
      startNote();
    }
  }

  bool held() const { return held_; }
  bool sounding() const { return held_ || playing_; }

 private:
  void startNote() {
    noteStart_ = millis();
    const Note& note = notes_[index_];
    if (note.hz > 0) {
      sound(note.hz);
      gapPending_ = true;
    } else {
      silence();
      gapPending_ = false;
    }
  }

  void sound(uint16_t hz) {
    if (passive_) tone(pin_, hz);
    else digitalWrite(pin_, HIGH);  // the beeper makes its own 2.8 kHz
  }

  void silence() {
    if (passive_) noTone(pin_);
    digitalWrite(pin_, LOW);
  }

  int pin_;
  bool passive_;
  bool held_ = false;
  bool playing_ = false;
  bool gapPending_ = false;
  Note notes_[kMaxNotes];
  size_t count_ = 0;
  size_t index_ = 0;
  unsigned long noteStart_ = 0;
};

static Buzzer chime(BUZZER_PIN_NUM, true);

// ---------------------------------------------------------------------------
// Core adapters
// ---------------------------------------------------------------------------

static bool valueMeansOn(const char* value) {
  return value && (strcasecmp(value, "on") == 0 || strcmp(value, "1") == 0 || strcasecmp(value, "true") == 0);
}

class ChimeActuatorAdapter : public BbhActuatorAdapter {
 public:
  void begin() override { chime.begin(); }

  void describeActuators(BbhActuatorDefinition* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    if (maxCount > 0) out[outCount++] = {"buzzer", "Chime", "buzzer"};
  }

  bool applyCommand(const char* key, const char* command, const char* value) override {
    if (strcmp(key, "buzzer") != 0) return false;
    Buzzer* b = &chime;
    if (strcmp(command, "play") == 0) {
      if (!b->play(value)) Serial.println("Tune not understood (expected RTTTL); nothing played.");
    } else if (strcmp(command, "on") == 0) {
      b->hold(true);
    } else if (strcmp(command, "set") == 0) {
      b->hold(valueMeansOn(value));
    } else {
      b->hold(false);  // "off" and anything unrecognised fail safe: silent
    }
    return true;
  }

  // Only a held buzzer reports "on": a tune is momentary and is over by the time
  // anyone looks, so it never leaves the control showing on.
  void reportState(BbhActuatorState* out, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    if (maxCount > 0) out[outCount++] = {"buzzer", chime.held() ? "on" : "off"};
  }

  void tick() override { chime.tick(); }
};

// The claim needs at least one sensor: report whether the chime is sounding.
class ChimeSensorAdapter : public BbhSensorAdapter {
 public:
  void begin() override {}
  void describeSensors(BbhSensorDefinition* definitions, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    if (maxCount > 0) definitions[outCount++] = {"sounding", "buzzer_feedback", "state"};
  }
  void readTelemetry(BbhTelemetryReading* readings, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    float v = chime.sounding() ? 1.0f : 0.0f;
    if (maxCount > 0) readings[outCount++] = {"sounding", v, "state", true};
  }
};

const BbhFirmwareCoreConfig kFirmwareConfig = {
    "chime-1.0.0",
    "CHIME-SETUP",
    {
        BBH_BOOTSTRAP_BROKER_HOST,
        BBH_BOOTSTRAP_BROKER_PORT,
        BBH_BOOTSTRAP_USERNAME,
        BBH_BOOTSTRAP_PASSWORD,
        BBH_BOOTSTRAP_CLIENT_ID,
        BBH_BOOTSTRAP_CLAIM_TOPIC,
        BBH_BOOTSTRAP_REPLY_PREFIX,
        "Chime",
    },
    {
        BBH_LOCAL_USERNAME,
        BBH_LOCAL_PASSWORD,
        BBH_SETUP_AP_PASSWORD,
    },
    {
        STATUS_LED_PIN,    // blueLedPin: onboard LED, lit when Wi-Fi and MQTT are healthy
        -1,                // redLedPin: none fitted
        RESET_BUTTON_PIN,  // resetButtonPin
    },
    {
        60000UL,  // telemetryIntervalMs: unused by the core (portal "Reading interval")
        60000UL,  // statusIntervalMs
        20000UL,  // wifiConnectTimeoutMs
        5000UL,   // mqttRetryMs
        30000UL,  // bootstrapClaimIntervalMs
        5000UL,   // resetHoldMs
        250UL,    // redBlinkMs
    },
};

static ChimeSensorAdapter sensorAdapter;
static ChimeActuatorAdapter actuatorAdapter;
static BbhIotFirmwareCore firmwareCore(kFirmwareConfig, sensorAdapter, actuatorAdapter);

void setup() {
  firmwareCore.setup();
}

void loop() {
  firmwareCore.loop();  // also ticks the tune player
}
