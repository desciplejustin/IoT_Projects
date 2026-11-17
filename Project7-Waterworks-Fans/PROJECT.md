# Project7-Waterworks-Fans

## Purpose

Temperature-controlled fans for the room by the waterworks: one ESP32 reads a DS18B20 and
switches three fans through relays. It combines Project1/Project4's DS18B20 sensor and
Project6's relay actuator path on the shared core.

## Board / platform

NodeMCU-32 (Ai-Thinker ESP32-WROOM-32, ESP32-D0WD-V3, 4 MB flash, CH340 USB bridge
`1A86:7523`), `esp32dev`, espressif32 / Arduino. Bench unit MAC `34:94:54:35:13:fc`.

Partition table `huge_app.csv` (3 MB app, 896 KB LittleFS): the core does not fit the default
1.25 MB app slot on espressif32 8.x, and the core's offline buffer needs 256 KB of LittleFS.

## Environments

- `fans_app` (default): the real firmware in `src/fans_app.cpp`.
- `temp_app`: the same firmware built with `WITH_FANS=0`, a temperature-only node (one DS18B20 on
  GPIO4, no actuators, setup network `TEMP-SETUP-…`, firmware `temp-node-1.0.0`). Use it for any
  new single-probe sensor box. Identity comes from the board's MAC, so no per-board edits.
- `bench`: USB-serial bench test in `src/main.cpp`, no network, read and clicked by
  `tools/temperature-monitor.html`. Two fans only.

```bash
pio run -d Project7-Waterworks-Fans -e fans_app -t upload
pio device monitor -d Project7-Waterworks-Fans -e fans_app
```

## Wiring

| Part | Connection |
|---|---|
| DS18B20 probe | red to 3V3, black to GND, yellow to GPIO4; 4.7 kΩ from yellow to 3V3 |
| Relay board A (2-ch, JQC-3FF-S-Z, 5 V, active-low) | VCC to 5V, GND to GND, IN1 to GPIO16 (fan_1), IN2 to GPIO17 (fan_2) |
| Relay board B | VCC to 5V, GND to GND, IN1 to GPIO18 (fan_3), IN2 spare |
| Factory reset (optional) | push button from GPIO14 to GND, hold 5 s |

Leave each relay board's JD-VCC jumper on. The fan side of each relay is 230 V and is wired by
an electrician through COM and NO, so a fan stops if the controller loses power.

## Sensors and actuators (claim)

- Sensor `probe_1`, type `temperature`, unit `C`.
- Actuators `fan_1`, `fan_2`, `fan_3`, type `relay` (the backend has no `fan` type), named
  "Fan 1".."Fan 3". They auto-register when the claim is approved.

## Behaviour and intervals

Temperature is published at the setup portal's reading interval (default 5 minutes; 1 minute
suits fan control better). Fans start OFF at boot and change only on an `actuator_command`. The
thresholds live in the IoT module as `sensor_threshold` automations on `probe_1` (for example
fan_1 on at ≥ 28 °C and off at ≤ 26 °C), so if Wi-Fi or the server is down the fans hold their
last state. A local over-temperature fallback is a possible later addition.

Bootstrap broker: LIVE BeagleBone `10.24.16.176:1883` (setup portal can override). Setup Wi-Fi
network: `FANS-SETUP-…`, password from `shared_libs/bbh_secrets.ini`.

## Current status

`fans_app` builds (45% of the 3 MB app slot) with the shared bootstrap credentials. Next:
flash, join Wi-Fi through the setup portal, approve the claim in the IoT module, then add the
fan automations.

## ESP8266 temperature node (`temp8266_app`)

`temp8266_app` builds the same sketch with `WITH_FANS=0` for an ESP8266 NodeMCU, for
example one sitting on a screw-terminal adapter. The DS18B20 data line is on
**D2 (GPIO4)** with a 4.7 kΩ pull-up from D2 to 3V3; red goes to 3V3 and the
remaining wire to GND. The core status LED is off on this board, because the
NodeMCU's onboard LED is active-low. The setup network is `TEMP-SETUP-<MAC>`.

2026-11-12: NodeMCU MAC 40:91:51:4d:96:bd (`/dev/cu.usbserial-0001`) arrived
boot-looping with `rf_cal[0] !=0x05,is 0xFF`: an old SDK image without its RF
init data. Erasing it and flashing `temp8266_app` fixed it. It now boots into
`TEMP-SETUP-4091514D96BD`.

### Two probes (`temp8266_2probe_app`)

`TEMP_PROBE_COUNT=2` reports `probe_1` and `probe_2` from one bus. Each probe is
pinned to its ROM code (`PROBE_1_ROM` / `PROBE_2_ROM`), because bus order follows
ROM codes: on this board the new probe enumerates first, so an unpinned build would
have swapped them. Board 40:91:51:4d:96:bd ("Inverter Room Temp Sensor",
`SENSORNODE-514D96BD`): probe_1 = `2865DB37000000D6` (taped "1"), probe_2 =
`2841DF35000000A4`. Both report as of 2026-11-12 12:17. **probe_2 is not yet
registered on the backend.** The retained approval lists only probe_1, so it has to
be added server-side; see the skill's backend note 7c.

## Waterworks fan box on the ESP8266 (`fans8266_app`)

Live since 2026-11-12 as `SENSORNODE-96099FBD` ("Waterworks Fans Sensor Node"), NodeMCU
c8:2b:96:09:9f:bd on a breadboard: relays IN on D5/D6/D7, DS18B20 on D2. `fan_1` = Top Fan,
`fan_2` = Middle Fan, `fan_3` = Bottom Fan.

The installed fans run while their relay is released, so firmware 1.0.0 showed them
backwards (app "Off" = fan running). `waterworks-fans-1.1.0` sets
`FAN_RUNS_WHEN_RELAY_RELEASED=1`, which makes "on" mean "fan running". Consequence: with the
controller unpowered or restarting, all fans run. Built 2026-11-13, **not flashed yet** (the
board has no OTA; it needs the laptop on its USB port).
