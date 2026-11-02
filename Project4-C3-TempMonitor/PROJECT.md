# Project4 — C3 Temp Monitor

## Purpose

Single **DS18B20 temperature probe** on an ESP32-C3, reporting on the shared BBH
wire contract via the standard bootstrap/claim onboarding flow. This is the bench
reference build for the C3 board family — the smallest complete device on the
shared core (one sensor, no actuators).

## Hardware

- **Board:** ESP32-C3-DevKitM-1 (`esp32-c3-devkitm-1`)
- **Platform / framework:** `espressif32` / Arduino
- **USB:** **native USB-CDC**, VID:PID `303A:1001` — no UART bridge chip. Built
  with `ARDUINO_USB_MODE=1` + `ARDUINO_USB_CDC_ON_BOOT=1`.
- **Port:** pinned to **COM10** (`upload_port` / `monitor_port`). This bench has
  several USB-serial boards, so the port is pinned rather than auto-detected. If
  Windows renumbers it, switch to `hwgrep://303A:1001`.
- **Firmware core:** shared `BBHIotFirmwareCore` (2-arg sensor-only constructor).

## Sensor inventory

| Sensor key | Sensor type   | Unit | Source                        |
|------------|---------------|------|-------------------------------|
| `probe_1`  | `temperature` | `C`  | DS18B20 at 1-wire **index 0** |

`C` is a canonical unit, so the claim passes the backend's unit gate.

## Pin map

| Function             | GPIO | Strapping | Notes                                        |
|----------------------|------|-----------|----------------------------------------------|
| DS18B20 data (1-wire)| 4    | no        | needs a **4.7 kΩ pull-up** to 3V3            |
| Blue LED (healthy)   | 5    | no        | wire a **discrete** LED (see below)           |
| Red LED (fault)      | 6    | no        | wire a **discrete** LED (see below)           |
| Factory-reset button | 9    | yes (BOOT)| onboard **BOOT** button, active-low long-press|

⚠️ **The onboard LED is an addressable RGB on GPIO8, not a plain LED.** The core's
`blueLedPin` / `redLedPin` (GPIO5/6 here) only light up if you wire discrete LEDs
to those pins — with nothing wired, the firmware runs fine but has no visual state
indication. GPIO9 is a strapping pin, but it is the DevKitM-1's BOOT button and is
only pressed intentionally at runtime, so its strapping role is never triggered.

## Wiring

DS18B20: `VDD → 3V3`, `GND → GND`, `DATA → GPIO4`, plus a 4.7 kΩ resistor between
`DATA` and `3V3`. Parasitic power is not used.

The sensor is read by **bus index 0**, not a hard-coded ROM address, so any single
DS18B20 probe works without a rebuild. Use the `c3_scan` env to list ROM codes and
confirm wiring before running the real firmware.

## Telemetry

- One `temperature` reading per cycle on `{topic_base}/telemetry`, with `message_id`
  dedup and store-and-forward buffering, per CONTRACT.md.
- A failed read returns `DEVICE_DISCONNECTED_C` and is marked **invalid** rather
  than published as a bogus value.
- **Cadence:** `readingIntervalMinutes_` — default **5 minutes**, settable in the
  setup portal ("Reading interval (minutes)", 1–1440). The core does **not** use
  `BbhTimingConfig.telemetryIntervalMs`; that field is currently dead.
- Status heartbeat every **60 s** on `{topic_base}/status`.

## Bootstrap defaults

- Setup-AP prefix: `C3TEMP-SETUP`
- Firmware version: `c3-temp-1.0.0`
- Location hint: `Test Bench`
- Dev bootstrap broker: `10.24.16.105:1883` (DHCP-volatile — the setup portal's
  broker-IP field overrides it at runtime; suspect a stale IP first if claims get
  no reply).

## Build environments

| Env       | Purpose                                                              |
|-----------|----------------------------------------------------------------------|
| `c3_app`  | Full firmware (default). Standard creds via `${bbh_secrets.build_flags}`. |
| `c3_scan` | DS18B20 ROM-code / wiring scan helper (`SENSOR_ID_SCAN_ONLY=1`). Sets `lib_ignore = BBHIotFirmwareCore` so the unused core isn't compiled. |

```powershell
$pio = "C:\Users\Justin\AppData\Roaming\Python\Python314\Scripts\pio.exe"
& $pio run -d Project4-C3-TempMonitor -e c3_app            # build
& $pio run -d Project4-C3-TempMonitor -e c3_app -t upload  # flash
& $pio device monitor -e c3_app                            # 115200
```

## Baseline deviations

- **Index-based sensor read, not a pinned ROM address.** Any probe on the bus at
  index 0 is reported as `probe_1`. Fine for a single-probe bench device; a
  multi-probe or field build should pin explicit ROM addresses so a sensor swap
  can't silently reassign channels.
- **Status LEDs are not populated by default** — the core's LED pins point at
  GPIO5/6, which need discrete LEDs wired (the onboard RGB on GPIO8 is not driven).
- **`BBH_WIFI_HIGH_PERFORMANCE=1`** — max TX power, modem sleep off. Appropriate
  for this mains-powered bench device; omit the flag for battery builds.

## Current status

Builds clean against the multi-chip shared core (`platform_compat.h` seam) and
flashes to the C3 on COM10. Remaining verification is the standard
FIRMWARE_BASELINE.md checklist — portal onboarding, claim → approve → runtime,
reboot persistence, `boot_seq` continuity, and factory reset.
