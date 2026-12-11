# Project7 — HR Siren

## Purpose

A **one-relay siren driver** the backend triggers over the shared BBH wire contract
(CONTRACT.md → *Actuator control*). The relay is exposed as **six one-shot
actuators**, one per siren pattern: an `on` command runs the pattern, then the relay
drops out and the actuator goes back to `off` **by itself**.

## Hardware

- **Board:** ESP8266 NodeMCU (`nodemcuv2`, ESP8266EX, CP210x USB-UART, 4 MB flash;
  bench MAC `e0:98:06:15:39:67`, enumerated COM3)
- **Platform / framework:** `espressif8266` / Arduino
- **Firmware core:** shared `BBHIotFirmwareCore` (ESP8266 / LittleFS backend)

> This board has the same USB signature as the Project5 NodeMCU (`10C4:EA60`,
> serial `0001`, COM3). Check the MAC with `esptool flash_id` before uploading so
> the wrong unit isn't overwritten.

## Outputs

| Function | NodeMCU | GPIO | Notes                                   |
|----------|---------|------|-----------------------------------------|
| Relay    | D1      | 5    | non-strapping; drives the siren         |

### Actuators (backend-controlled, one-shot)

Declared in the bootstrap claim's `actuators[]`, so they auto-register on approval.

| actuator_key | Pattern               | Total | Relay ON windows                  |
|--------------|-----------------------|-------|-----------------------------------|
| `siren_a`    | 3 s on / 2 s off      | 10 s  | 0–3 s, 5–8 s                      |
| `siren_b`    | 2 s on / 1 s off      | 10 s  | 0–2 s, 3–5 s, 6–8 s, 9–10 s       |
| `siren_c`    | 1 s on / 1 s off      | 10 s  | every even second (5 blasts)      |
| `siren_d`    | 0.5 s on / 0.5 s off  | 10 s  | first half of every second (10 blasts) |
| `siren_e`    | continuous            | 10 s  | 0–10 s                            |
| `siren_f`    | single blast          | 3 s   | 0–3 s                             |

Behaviour:

- `command: "on"` (or `set` with a truthy value) **starts the pattern**. The device
  ACKs `state: "on"` for that key immediately.
- When the pattern's total time elapses the relay is released and the device
  publishes the state again with that key `"off"` — **no `off` command is needed**.
- `command: "off"` cancels that key's pattern immediately (no effect if it isn't the
  one running).
- All patterns share one relay, so **only one runs at a time**: triggering another
  replaces the running one; re-triggering the running one restarts it.
- The pattern is rendered locally and non-blocking, so it completes even if
  WiFi/MQTT drops mid-run. A reboot always comes up with the relay OFF.

Timings live in the `kPatterns` table at the top of `src/main.cpp` — add an option
by appending a row (max 8, the core's `kMaxActuators`). New keys register on the
backend at claim time, so an already-onboarded device must be re-bootstrapped
(factory reset → re-approve) to pick them up.

### Support pins

| Function             | NodeMCU | GPIO | Notes                                         |
|----------------------|---------|------|-----------------------------------------------|
| Blue LED (healthy)   | D7      | 13   | optional discrete LED                         |
| Red LED (fault)      | D0      | 16   | optional discrete LED                         |
| Factory-reset button | D3      | 0    | onboard **FLASH** button (active-low, long-press) |

## Relay polarity (verify before connecting the siren)

`RELAY_ACTIVE_LOW` at the top of `src/main.cpp` — currently **`true`** (pin idles
HIGH, relay energises on a LOW drive), set 2026-12-03 for the fitted relay board. If
the relay is on at idle / the sense is inverted, set it to `false`. `begin()` latches the
OFF level before enabling the pin so a correct setting means no chirp at boot.

## Onboarding sensor

The claim requires ≥1 canonical sensor even for actuator devices:

| sensor_key     | sensor_type    | unit    | value                         |
|----------------|----------------|---------|-------------------------------|
| `siren_active` | siren_feedback | `state` | 1 = a pattern is running, 0 = idle |

It is sampled at the telemetry interval (default 5 min), so it almost always reads
0 — the live view is the actuator `…/state` topic.

## Self-test (wiring verification)

Build/flash `hrsiren_selftest`: runs each pattern in turn with a 3 s pause between,
repeating, logging each relay edge with a timestamp. Standalone (no core).

## Bootstrap defaults

- Setup-AP prefix: `HRSIREN-SETUP`
- Firmware version: `hr-siren-1.0.0`
- Location hint: `HR`
- Dev bootstrap broker: `10.24.16.105:1883` (DHCP-volatile — override in the setup
  portal if claims get no reply).

## Baseline deviations

- **One-shot (self-clearing) actuators** — first device whose actuator state changes
  without a command. Uses the core's `BbhActuatorAdapter::consumeStateChanged()` hook
  so the auto-off is published on `{topic_base}/state`.

## Current status

`hrsiren_app` flashed 2026-12-03. The board was not blank: it kept WiFi credentials
and an approved config from earlier firmware, so it boots straight into runtime as
`SENSORNODE-06153967` and posts `siren_active` telemetry. Because no new claim was
sent, the **siren actuators are not yet registered** on the backend. Next: factory
reset (hold FLASH 5 s) → redo the setup portal → approve the new claim; confirm relay
polarity; then confirm an `on` command runs the pattern and `current_state` returns
to `off`.
