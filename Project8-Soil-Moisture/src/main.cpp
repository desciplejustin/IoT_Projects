// Project8 — Soil Moisture
//
// One resistive soil-moisture fork (YL-69 / FC-28 style) read through its blue
// LM393 driver board's analog output (AO), reported as `moisture_1` in `%` on the
// shared BBH wire contract. Builds for an ESP8266 NodeMCU or a classic ESP32
// DevKit (pin map below). See PROJECT.md for wiring and calibration.
//
// The probe is POWERED ONLY WHILE READING (its VCC comes from a GPIO). DC across a
// bare resistive fork electrolyses the copper and it corrodes away within weeks if
// left powered. Each sample powers the board, lets it settle, averages a short
// burst of ADC reads, then powers it off again: about 1% duty. Sampling is
// non-blocking (poll() runs in loop()), and readTelemetry() returns the last
// completed sample.

#include <Arduino.h>

// ---------------------------------------------------------------------------
// Pin map per chip
// ---------------------------------------------------------------------------
#if defined(ARDUINO_XIAO_ESP32C3)
//   Seeed XIAO ESP32-C3, the battery build (env soilxiao_app, deep sleep).
//   Same GPIOs as the DevKitC-02 so the probe wiring carries over:
//   probe power (VCC)   D4    GPIO6    not a strapping pin
//   probe signal (AO)   D2    GPIO4    ADC1_CH4 (A2)
//   user LED            -     -        none on the XIAO (only the charge LED)
//   factory reset       -     GPIO9    onboard BOOT button, hold 5 s while awake
//   battery             BAT+ / BAT-    pads on the underside, 1-cell 3.7 V LiPo;
//                                      the board charges it from USB-C
static const uint8_t kProbePowerPin = 6;
static const uint8_t kProbeAdcPin = 4;
static const int kSampleLedPin = -1;
static const bool kSampleLedActiveLow = false;
static const int kCoreBlueLedPin = -1;
static const int kResetButtonPin = 9;
static const int kAdcMax = 4095;          // 12-bit
static const int kMinValidRaw = 60;       // ~0 V: AO/VCC wire is off, not "wet"
#define SOIL_WIRING_HINT "check AO->D2 and VCC->D4 wires"
#ifndef SOIL_DRY_RAW
#define SOIL_DRY_RAW 4095
#endif
#ifndef SOIL_WET_RAW
#define SOIL_WET_RAW 1450
#endif
#elif defined(ARDUINO_ARCH_ESP32) && defined(CONFIG_IDF_TARGET_ESP32C3)
//   ESP32-C3-DevKitC-02 (board labels are GPIO numbers)
//   probe power (VCC)   6     GPIO6    not a strapping pin
//   probe signal (AO)   4     GPIO4    ADC1_CH4. Only GPIO0-4 are ADC1 on the C3;
//                                      GPIO5 is ADC2 and stops working once WiFi is on
//   onboard RGB LED     -     GPIO8    addressable, not a plain LED: the core LEDs are
//                                      off, and the sampler flashes it green per reading
//   factory reset       -     GPIO9    onboard BOOT button, hold 5 s
static const uint8_t kProbePowerPin = 6;
static const uint8_t kProbeAdcPin = 4;
static const int kSampleLedPin = 8;
#define SOIL_SAMPLE_LED_RGB 1
static const bool kSampleLedActiveLow = false;
static const int kCoreBlueLedPin = -1;
static const int kResetButtonPin = 9;
static const int kAdcMax = 4095;          // 12-bit
static const int kMinValidRaw = 60;       // ~0 V: AO/VCC wire is off, not "wet"
#define SOIL_WIRING_HINT "check AO->4 and VCC->6 wires"
#ifndef SOIL_DRY_RAW
#define SOIL_DRY_RAW 4095
#endif
#ifndef SOIL_WET_RAW
#define SOIL_WET_RAW 1300
#endif
#elif defined(ARDUINO_ARCH_ESP32)
//   Classic ESP32 DevKit / NodeMCU-32 (board label D<n> == GPIO n)
//   probe power (VCC)   D25   GPIO25   not a strapping pin
//   probe signal (AO)   D34   GPIO34   ADC1 (ADC2 pins stop working once WiFi is on)
//   onboard blue LED    -     GPIO2    core health LED (active-high), as on Project7
//   factory reset       D14   GPIO14   optional button to GND, hold 5 s (as on Project7;
//                                      not GPIO0, which a serial monitor's DTR can hold low)
static const uint8_t kProbePowerPin = 25;
static const uint8_t kProbeAdcPin = 34;
static const int kSampleLedPin = -1;      // GPIO2 belongs to the core here
static const bool kSampleLedActiveLow = false;
static const int kCoreBlueLedPin = 2;
static const int kResetButtonPin = 14;
static const int kAdcMax = 4095;          // 12-bit
static const int kMinValidRaw = 60;       // ~0 V: AO/VCC wire is off, not "wet"
#define SOIL_WIRING_HINT "check AO->D34 and VCC->D25 wires"
#ifndef SOIL_DRY_RAW
#define SOIL_DRY_RAW 4095
#endif
#ifndef SOIL_WET_RAW
#define SOIL_WET_RAW 1300
#endif
#else
//   ESP8266 NodeMCU (NodeMCU labels)
//   probe power (VCC)   D5    GPIO14   not a strapping pin
//   probe signal (AO)   A0    ADC      NodeMCU's onboard divider scales 0-3.3 V
//   onboard blue LED    D4    GPIO2    active-low; lit while sampling
//   factory reset       D3    GPIO0    onboard FLASH button (long-press)
static const uint8_t kProbePowerPin = 14;
static const uint8_t kProbeAdcPin = A0;
static const int kSampleLedPin = 2;
static const bool kSampleLedActiveLow = true;
// The core drives status LEDs active-HIGH; the NodeMCU's onboard LEDs are
// active-LOW and would read backwards, so the core LEDs are disabled here.
static const int kCoreBlueLedPin = -1;
static const int kResetButtonPin = 0;
static const int kAdcMax = 1024;
static const int kMinValidRaw = 15;
#define SOIL_WIRING_HINT "check AO->A0 and VCC->D5 wires"
#ifndef SOIL_DRY_RAW
#define SOIL_DRY_RAW 1024
#endif
#ifndef SOIL_WET_RAW
#define SOIL_WET_RAW 400
#endif
#endif

// Calibration (raw ADC). Read both values with the scan env:
//   SOIL_DRY_RAW  probe held in air          -> reported as 0 %
//   SOIL_WET_RAW  probe in a glass of water  -> reported as 100 %
// Set per board in platformio.ini (-D SOIL_DRY_RAW=... -D SOIL_WET_RAW=...).
static_assert(SOIL_DRY_RAW > SOIL_WET_RAW, "dry reading must be higher than wet");

#ifndef SENSOR_ID_SCAN_ONLY
#define SENSOR_ID_SCAN_ONLY 0
#endif

// One sample every 30 s in the real firmware (telemetry goes out every few
// minutes, so this is plenty); every second in scan mode for live feedback.
#if SENSOR_ID_SCAN_ONLY
static const unsigned long kSamplePeriodMs = 1000;
#else
static const unsigned long kSamplePeriodMs = 30000;
#endif
static const unsigned long kSettleMs = 200;        // board + divider settle after power-on
static const uint8_t kBurstReads = 8;              // ADC reads averaged per sample
static const unsigned long kBurstSpacingMs = 10;   // ESP8266: back-to-back ADC reads upset WiFi

static float rawToPercent(int raw) {
  float pct = (float)(SOIL_DRY_RAW - raw) * 100.0f / (float)(SOIL_DRY_RAW - SOIL_WET_RAW);
  if (pct < 0.0f) pct = 0.0f;
  if (pct > 100.0f) pct = 100.0f;
  return roundf(pct * 10.0f) / 10.0f;  // one decimal place
}

static void setSampleLed(bool on) {
  if (kSampleLedPin < 0) return;
#if defined(SOIL_SAMPLE_LED_RGB)
  rgbLedWrite(kSampleLedPin, 0, on ? 24 : 0, 0);  // dim green while sampling
#else
  digitalWrite(kSampleLedPin, (on != kSampleLedActiveLow) ? HIGH : LOW);
#endif
}

// ---------------------------------------------------------------------------
// Power-gated soil sampler, shared by scan mode and the full firmware.
// begin() leaves the probe OFF (the core calls it before the setup portal, which
// can block for minutes); the first sample starts on the first poll().
// ---------------------------------------------------------------------------
class SoilSampler {
 public:
  void begin() {
    pinMode(kProbePowerPin, OUTPUT);
    digitalWrite(kProbePowerPin, LOW);
    if (kSampleLedPin >= 0) {
#if !defined(SOIL_SAMPLE_LED_RGB)
      pinMode(kSampleLedPin, OUTPUT);
#endif
      setSampleLed(false);
    }
  }

  void poll() {
    unsigned long now = millis();
    switch (phase_) {
      case Phase::Idle:
        if (!started_ || now - cycleStartMs_ >= kSamplePeriodMs) {
          started_ = true;
          cycleStartMs_ = now;
          digitalWrite(kProbePowerPin, HIGH);
          setSampleLed(true);
          phase_ = Phase::Settling;
        }
        break;
      case Phase::Settling:
        if (now - cycleStartMs_ >= kSettleMs) {
          sum_ = 0;
          reads_ = 0;
          lastReadMs_ = now - kBurstSpacingMs;
          phase_ = Phase::Reading;
        }
        break;
      case Phase::Reading:
        if (now - lastReadMs_ >= kBurstSpacingMs) {
          lastReadMs_ = now;
          sum_ += analogRead(kProbeAdcPin);
          if (++reads_ >= kBurstReads) {
            digitalWrite(kProbePowerPin, LOW);
            setSampleLed(false);
            raw_ = (int)(sum_ / kBurstReads);
            if (raw_ > kAdcMax) raw_ = kAdcMax;
            sampleCount_++;
            phase_ = Phase::Idle;
          }
        }
        break;
    }
  }

  unsigned long sampleCount() const { return sampleCount_; }
  int raw() const { return raw_; }
  bool valid() const { return sampleCount_ > 0 && raw_ >= kMinValidRaw; }
  float percent() const { return rawToPercent(raw_); }

 private:
  enum class Phase { Idle, Settling, Reading };
  Phase phase_ = Phase::Idle;
  bool started_ = false;
  unsigned long cycleStartMs_ = 0;
  unsigned long lastReadMs_ = 0;
  uint32_t sum_ = 0;
  uint8_t reads_ = 0;
  int raw_ = 0;
  unsigned long sampleCount_ = 0;
};

SoilSampler soil;

#if SENSOR_ID_SCAN_ONLY

// Calibration / wiring check: prints every sample so you can read the dry (air)
// and wet (water) raw values and confirm the probe responds before onboarding.
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("Project8 Soil Moisture: calibration scan");
  Serial.printf("Current calibration: dry=%d wet=%d (ADC max %d)\n", SOIL_DRY_RAW, SOIL_WET_RAW, kAdcMax);
  Serial.println("Hold the fork in air, then dip it in water; note both raw values.");
  soil.begin();
}

void loop() {
  soil.poll();
  static unsigned long printed = 0;
  if (soil.sampleCount() != printed) {
    printed = soil.sampleCount();
    if (soil.valid()) {
      Serial.printf("raw=%4d  moisture=%5.1f %%\n", soil.raw(), soil.percent());
    } else {
      Serial.printf("raw=%4d  NO SIGNAL (" SOIL_WIRING_HINT ")\n", soil.raw());
    }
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
// ${bbh_secrets.build_flags}; these committed defaults are placeholders only.
#ifndef BBH_LOCAL_USERNAME
#define BBH_LOCAL_USERNAME "admin"
#endif
#ifndef BBH_LOCAL_PASSWORD
#define BBH_LOCAL_PASSWORD "changeme"
#endif
#ifndef BBH_SETUP_AP_PASSWORD
#define BBH_SETUP_AP_PASSWORD "bbh-setup"
#endif

class SoilAdapter : public BbhSensorAdapter {
 public:
  void begin() override {
    soil.begin();
    Serial.printf("Soil moisture: dry=%d wet=%d\n", SOIL_DRY_RAW, SOIL_WET_RAW);
  }

  void describeSensors(BbhSensorDefinition* definitions, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    if (maxCount > 0) {
      definitions[outCount++] = {"moisture_1", "soil_moisture", "%"};
    }
  }

  void readTelemetry(BbhTelemetryReading* readings, size_t maxCount, size_t& outCount) override {
    outCount = 0;
    if (maxCount > 0) {
      readings[outCount++] = {"moisture_1", soil.valid() ? soil.percent() : 0.0f, "%", soil.valid()};
    }
  }

  // Deep-sleep builds: the core waits for this wake's first sample (~0.3 s).
  bool readingReady() override { return soil.sampleCount() > 0; }
};

const BbhFirmwareCoreConfig kFirmwareConfig = {
    "soil-moisture-0.3.0",
    "SOIL-SETUP",
    {
        BBH_BOOTSTRAP_BROKER_HOST,
        BBH_BOOTSTRAP_BROKER_PORT,
        BBH_BOOTSTRAP_USERNAME,
        BBH_BOOTSTRAP_PASSWORD,
        BBH_BOOTSTRAP_CLIENT_ID,
        BBH_BOOTSTRAP_CLAIM_TOPIC,
        BBH_BOOTSTRAP_REPLY_PREFIX,
        "Soil",
    },
    {
        BBH_LOCAL_USERNAME,
        BBH_LOCAL_PASSWORD,
        BBH_SETUP_AP_PASSWORD,
    },
    {
        kCoreBlueLedPin,  // blueLedPin (see pin map)
        -1,               // redLedPin: none fitted
        kResetButtonPin,  // resetButtonPin (see pin map)
    },
    {
        60000UL,  // telemetryIntervalMs (UNUSED by the core; cadence is the portal's minutes)
        60000UL,  // statusIntervalMs
        20000UL,  // wifiConnectTimeoutMs
        5000UL,   // mqttRetryMs
        30000UL,  // bootstrapClaimIntervalMs
        5000UL,   // resetHoldMs (long-press to factory reset)
        250UL,    // redBlinkMs
    },
};

SoilAdapter sensorAdapter;
BbhIotFirmwareCore firmwareCore(kFirmwareConfig, sensorAdapter);

void setup() {
  firmwareCore.setup();
}

void loop() {
  soil.poll();  // non-blocking, power-gated sampling
  firmwareCore.loop();
}

#endif
