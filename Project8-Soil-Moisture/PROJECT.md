# Project8 — Soil Moisture

## Purpose

Measures soil moisture with one resistive fork probe and reports it as a
percentage (`moisture_1`, unit `%`) on the shared BBH wire contract.

## Hardware

- **Board:** NodeMCU (`nodemcuv2`, ESP8266EX, CP2102 USB-UART `10C4:EA60`, 4 MB
  flash, MAC `c8:2b:96:09:9f:bd`). On this Mac it enumerates as
  `/dev/cu.usbserial-0004`.
- **Sensor:** resistive soil fork (YL-69 / FC-28 style) + blue LM393 driver board
  (pins VCC, GND, DO, AO). Only AO (analog) is used; DO (the comparator's
  threshold output) is left unconnected.
- **Platform / framework:** `espressif8266` / Arduino, shared `BBHIotFirmwareCore`.
- Nothing else is needed. The 4.7 kΩ resistors in the kit are not used here.

## Two boards, one sketch

`src/main.cpp` builds for both chips; the pin map is chosen at compile time.
**Use the ESP32** (`soil32_scan` / `soil32_app`) on the site network. The ESP8266
(`soil_scan` / `soil_app`) works but **cannot join `bbh_iot`**: both access
points (`08:FA:28:49:B3:E4` ch1, `4C:D6:29:C8:25:F4` ch11, WPA2-CCMP, about
-64 dBm) never answer its 802.11 authentication (disconnect reason 2
AUTH_EXPIRE, never associates, at 20.5 and 14 dBm). An ESP32 (Project7's fan box)
is on `bbh_iot`. IoT devices may not use the staff network `BBH0`.

ESP32 wiring (classic DevKit / NodeMCU-32):

| LM393 board pin | ESP32 pin   | Why                                          |
|-----------------|-------------|----------------------------------------------|
| VCC             | D25         | power only while sampling                    |
| GND             | GND         |                                              |
| AO              | D34         | ADC1 (ADC2 pins stop working with WiFi on)   |
| DO              | —           | not used                                     |

On the ESP32 the onboard LED (GPIO2) is the core health LED, as on Project7. The
optional factory-reset button goes on D14 to GND. GPIO0 is not used for reset,
because a serial monitor's DTR can hold it low.

## ESP8266 wiring

| LM393 board pin | NodeMCU pin | Why                                          |
|-----------------|-------------|----------------------------------------------|
| VCC             | D5 (GPIO14) | power only while sampling (see below)        |
| GND             | G (GND)     |                                              |
| AO              | A0          | analog moisture signal                       |
| DO              | —           | not used                                     |

The fork's two pins go to the LM393 board's 2-pin side with the two-wire jumper.
Either way round works.

Support pins: factory reset = onboard **FLASH** button (D3 / GPIO0, long-press
5 s). The onboard blue LED (D4 / GPIO2) flashes briefly on every reading.

## Why the probe is powered from D5, not 3V3

DC across a bare resistive fork electrolyses its copper, and it corrodes away
within weeks if it is powered all the time. The sketch powers the board for about
0.3 s every 30 s (settle 200 ms, then average 8 reads spaced 10 ms apart), which
is about 1% of the time. The LM393 board draws about 2–3 mA, well within a GPIO's
limit. Its own power LED therefore only blinks during a reading.

## Calibration

Moisture % = `(SOIL_DRY_RAW − raw) / (SOIL_DRY_RAW − SOIL_WET_RAW) × 100`,
clamped to 0–100. Raw is the ESP8266 ADC (0–1024).

1. `pio run -e soil_scan -t upload`, then `pio device monitor -e soil_scan`.
2. Hold the fork in air and note `raw` (this is `SOIL_DRY_RAW`).
3. Stand the fork in a glass of water up to the line where the gold stops, and
   note `raw` (this is `SOIL_WET_RAW`).
4. Put both numbers in `[soil_cal]` in `platformio.ini`, then flash `soil_app`.

Calibrated 2026-11-12 on this board: dry `1024` (air), wet `330` (tap water read
320–327). Air is drier than any real
soil, so dry soil reads a little above 0 %. A raw value below 15 means
AO or VCC is disconnected, and the reading is sent as **invalid**, not as "wet".

## Telemetry

- `moisture_1`, `sensor_type = "soil_moisture"`, `unit = "%"`, one decimal place.
- Sampled every 30 s. Sent every **Reading interval** minutes (portal setting,
  default 5, minimum 1).
- Status heartbeat every 60 s.

## Bootstrap defaults

- Setup Wi-Fi network: `SOIL-SETUP-…`
- Firmware version: `soil-moisture-0.1.0`
- Location hint: `Soil`
- Bootstrap broker: LIVE `10.24.16.176:1883` (the portal's broker-IP field
  overrides it).

## Baseline deviations

- Core status LEDs are disabled (`-1`). The core drives LEDs active-high and the
  NodeMCU's onboard LEDs are active-low, so they would read backwards. The sketch
  blinks the onboard blue LED during each reading instead.

## Current status

- 2026-11-12: `soil_scan` and `soil_app` build. `soil_scan` flashed and verified
  on the board: with nothing wired it prints `raw=12 NO SIGNAL` as designed.
- 2026-11-12: wired (VCC→D5, GND→G, AO→A0), calibrated, flash erased, and
  `soil_app` flashed. The board reached the setup portal `SOIL-SETUP-C82B96099FBD`.
- 2026-11-12: the ESP8266 cannot join `bbh_iot` (see *Two boards, one sketch*).
  The sketch now also builds for ESP32 (`soil32_*`, verified building). Next:
  plug in an ESP32, pin its port in `[esp32]`, calibrate with `soil32_scan`,
  flash `soil32_app`, then onboard.
- 2026-11-12 08:47: **onboarded on the ESP32-C3-DevKitC-02** (MAC 7c:df:a1:b3:95:4c,
  `/dev/cu.usbserial-130`, wiring VCC→6, GND→GND, AO→4, calibrated dry 4095 /
  wet 1450). It joined `bbh_iot` once the correct password was entered; the earlier
  refusals were the wrong password (see the skill's bbh_iot note). Device key
  `SENSORNODE-B3A1DF7C`; runtime MQTT connected; the first telemetry was
  `moisture_1=0.00` (fork in air, valid).
- 2026-11-17: **battery build drafted, not yet run on hardware.** New envs
  `soilxiao_scan` / `soilxiao_app` for a Seeed XIAO ESP32-C3 on a 1-cell LiPo
  (wiring VCC→D4, GND→GND, AO→D2; same GPIOs 6/4 as the DevKitC). The app env
  sets `BBH_DEEP_SLEEP=1` (new, opt-in core flag, off for every other build):
  once onboarded, each timer wake samples, joins WiFi (10 s cap, never the setup
  AP), posts one reading or buffers it, drains up to 48 buffered records, then
  sleeps for the portal's *Reading interval* minus the awake time. Power-on or
  RESET stays awake 3 min first (local status page, BOOT-hold factory reset).
  Set the reading interval to 15 at onboarding, and raise this device's
  `offline_after_minutes` in the IoT module to ~35, or it shows offline between
  posts. A sleeping node only sees a credential rotation if `/config` is retained.

## Battery build (soilxiao_app)

- Power the XIAO from the BAT+/BAT− pads on its underside (1-cell 3.7 V LiPo); it
  charges from USB-C. Don't use a USB power bank: most switch off at deep-sleep
  current and never switch back on.
- Native USB disappears while it sleeps. To reflash: hold BOOT, tap RESET,
  release BOOT, upload.
- Each wake's serial log ends with `Deep sleep N s (awake X ms since boot ...)`.
  Battery estimates are guesses until that number is read off a real wake.
- If the broker refuses this node's credentials 5 wakes running, it drops back to
  bootstrap and stays awake to re-claim, which drains the battery. Re-approve it
  promptly.
- The awake-ms log line is only visible with USB attached, so it measures a
  USB-powered wake; a battery wake should be similar but isn't measured.
