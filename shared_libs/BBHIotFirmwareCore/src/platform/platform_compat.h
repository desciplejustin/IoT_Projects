#pragma once
//
// platform_compat.h — the ONE place chip-family differences live.
//
// BBHIotFirmwareCore is a single, shared, chip-agnostic body of logic
// (bootstrap/claim, MQTT, telemetry buffering, diagnostics UI, state machine).
// Everything that genuinely differs between ESP32 and ESP8266 — persistence,
// the local web server class, WiFi TX-power/sleep control, the factory MAC, and
// filesystem mount — is aliased or wrapped here and selected at COMPILE TIME by
// the Arduino core's ARDUINO_ARCH_* define.
//
// Consequence (the design goal): a change to core logic benefits EVERY board
// automatically, and adding a new chip family means adding one branch here plus
// a backend shim — never forking the core. Keep the core free of #ifdef; if you
// reach for a platform macro in BBHIotFirmwareCore.cpp, add a wrapper here
// instead.
//
#include <Arduino.h>
#include <LittleFS.h>

#if defined(ARDUINO_ARCH_ESP32)

#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <esp_sleep.h>

using BbhPreferences = Preferences;
using BbhWebServer = WebServer;

// Factory MAC as 6 bytes, most-significant first. Preserves the exact byte
// order the fleet's ESP32 devices already derive their hardware_id from — do
// not "simplify" this to WiFi.macAddress() on ESP32 or every device re-onboards.
inline void bbhPlatformMacBytes(uint8_t out[6]) {
  uint64_t mac = ESP.getEfuseMac();
  out[0] = static_cast<uint8_t>(mac >> 40);
  out[1] = static_cast<uint8_t>(mac >> 32);
  out[2] = static_cast<uint8_t>(mac >> 24);
  out[3] = static_cast<uint8_t>(mac >> 16);
  out[4] = static_cast<uint8_t>(mac >> 8);
  out[5] = static_cast<uint8_t>(mac);
}

// Whole-dBm TX power. wifi_power_t is in 0.25 dBm units, so scale by 4;
// esp_wifi_set_max_tx_power clamps to the nearest supported bracket.
inline void bbhPlatformSetTxPowerDbm(uint8_t dbm) {
  WiFi.setTxPower(static_cast<wifi_power_t>(dbm * 4));
}

// Low-power profile for the captive setup AP (~8.5 dBm) — the operator is right
// next to the device, and full power browns out the SoftAP on USB power.
inline void bbhPlatformSetTxPowerApLow() {
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
}

// Disable modem sleep for stabler RSSI / faster reconnects (mains-powered only).
inline void bbhPlatformDisableModemSleep() {
  WiFi.setSleep(false);
}

// Timer deep sleep (battery builds, BBH_DEEP_SLEEP=1). The RTC keeps wall-clock
// time and BBH_RTC_DATA variables across sleep; everything else restarts from
// setup() on wake.
#define BBH_RTC_DATA RTC_DATA_ATTR
inline bool bbhPlatformDeepSleepSupported() {
  return true;
}
inline bool bbhPlatformWokeFromTimer() {
  return esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_TIMER;
}
inline void bbhPlatformDeepSleep(uint32_t seconds) {
  esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(seconds) * 1000000ULL);
  esp_deep_sleep_start();
}

// Mount LittleFS, formatting on first use / mount failure.
inline bool bbhPlatformFsBegin() {
  return LittleFS.begin(true);
}

inline const char* bbhWifiReasonText(uint8_t reason);  // shared, below

// The SAVED station network name and password length. WiFi.SSID() on ESP32 is the
// connected network (empty while still trying), so read the driver config.
inline void bbhPlatformSavedWifi(String& ssid, size_t& pskLength) {
  wifi_config_t conf;
  ssid = "";
  pskLength = 0;
  if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return;
  ssid = String(reinterpret_cast<const char*>(conf.sta.ssid));
  pskLength = strnlen(reinterpret_cast<const char*>(conf.sta.password), sizeof(conf.sta.password));
}

// Print every station disconnect with the driver's reason code, so "won't join"
// says WHY (wrong password, network not found, router ignoring the board)
// instead of the bare "disconnected / still negotiating". Installed once.
inline void bbhPlatformLogWifiDisconnects() {
  static bool installed = false;
  if (installed) return;
  installed = true;
  WiFi.onEvent(
      [](WiFiEvent_t, WiFiEventInfo_t info) {
        uint8_t r = info.wifi_sta_disconnected.reason;
        Serial.printf("\nWiFi disconnect reason %u: %s\n", r, bbhWifiReasonText(r));
      },
      ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
}

#elif defined(ARDUINO_ARCH_ESP8266)

#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>

#include "BbhPreferences8266.h"

using BbhPreferences = BbhPreferences8266;
using BbhWebServer = ESP8266WebServer;

// ESP8266 has no eFuse MAC API; the station MAC is the stable per-device id.
inline void bbhPlatformMacBytes(uint8_t out[6]) {
  WiFi.macAddress(out);
}

// ESP8266 sets TX power directly in dBm (0.0–20.5).
inline void bbhPlatformSetTxPowerDbm(uint8_t dbm) {
  WiFi.setOutputPower(static_cast<float>(dbm));
}

inline void bbhPlatformSetTxPowerApLow() {
  WiFi.setOutputPower(8.5f);
}

inline void bbhPlatformDisableModemSleep() {
  WiFi.setSleepMode(WIFI_NONE_SLEEP);
}

// Deep sleep is not supported here: waking an ESP8266 needs a GPIO16->RST wire
// the boards in this fleet do not have. BBH_DEEP_SLEEP=1 is ignored (logged).
#define BBH_RTC_DATA
inline bool bbhPlatformDeepSleepSupported() {
  return false;
}
inline bool bbhPlatformWokeFromTimer() {
  return false;
}
inline void bbhPlatformDeepSleep(uint32_t) {}

inline const char* bbhWifiReasonText(uint8_t reason);  // shared, below

inline void bbhPlatformSavedWifi(String& ssid, size_t& pskLength) {
  ssid = WiFi.SSID();  // ESP8266 returns the saved config here
  pskLength = WiFi.psk().length();
}

// See the ESP32 version. The handler object must outlive the call, hence static.
inline void bbhPlatformLogWifiDisconnects() {
  static WiFiEventHandler handler;
  if (handler) return;
  handler = WiFi.onStationModeDisconnected([](const WiFiEventStationModeDisconnected& e) {
    Serial.printf("\nWiFi disconnect reason %u: %s\n", (unsigned)e.reason, bbhWifiReasonText((uint8_t)e.reason));
  });
}

// ESP8266 LittleFS.begin() does not auto-format; format once on mount failure.
inline bool bbhPlatformFsBegin() {
  if (LittleFS.begin()) {
    return true;
  }
  if (!LittleFS.format()) {
    return false;
  }
  return LittleFS.begin();
}

#else
#error "BBHIotFirmwareCore: unsupported architecture (need ARDUINO_ARCH_ESP32 or ARDUINO_ARCH_ESP8266)"
#endif

// Plain words for the Wi-Fi driver's disconnect reasons. The numbers are the same
// on the ESP32 (IDF wifi_err_reason_t) and ESP8266 SDKs for every case listed.
inline const char* bbhWifiReasonText(uint8_t reason) {
  switch (reason) {
    case 15:
    case 204:
      return "WRONG PASSWORD (the router rejected the key in the handshake)";
    case 202:
      return "WRONG PASSWORD / authentication failed";
    case 2:
      return "authentication timed out: the router did not answer. A few are normal; an unbroken run is usually a WRONG PASSWORD (bbh_iot reports it this way), less often a blocked device";
    case 201:
      return "network not found (check the name, range, and that it is 2.4 GHz)";
    case 203:
      return "association refused by the router (MAC filter or too many clients?)";
    case 205:
      return "connection failed";
    case 210:
    case 211:
      return "network found, but its security mode is not one this board can use";
    case 8:
      return "left the network (normal when switching modes)";
    default:
      return "see the Wi-Fi reason code list";
  }
}
