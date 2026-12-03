# Project11 - Packhouse Alarm

An alarm for the packhouse that the IoT module controls. Stage 1 is a NodeMCU
ESP8266 driving one relay that switches a siren. The IoT module will switch it by
hand (Controls) or from automations. The relay board has a second channel, unused
for now (a strobe could go there later).

## Status (2026-12-03)

| Part | State |
| --- | --- |
| Controller | Works. Flashes and boots cleanly. |
| Relay wiring and polarity | Works. The relay switches on command from `tools/relay-control.html`. |
| `alarm_app` firmware | Builds. Has run on two boards and reached the setup portal. **Not onboarded.** |
| Board currently flashed with | `selftest` (for the relay page). Reflash `alarm_app` before onboarding. |
| Wi-Fi join | **Blocked.** See [Open issue](#open-issue-bbh_iot-refuses-the-board). |
| Siren | Wiring described below. Not yet connected or tested with the siren. |

## Open issue: `bbh_iot` refuses the board

The board cannot join `bbh_iot`. This is not a firmware or board fault:

- **Two boards fail the same way:** 80:7d:3a:7c:d2:b1, then the spare
  e0:98:06:15:39:67. Each attempt either logs `WiFi disconnect reason 2`
  (authentication timed out, the router never answered) or silently times out
  after 45 s.
- **The signal is fine:** `bbh_iot` is heard from 2 access points at about
  -63 dBm on channel 6. The Mac reports the channel-6 networks as WPA2 Personal,
  which the ESP8266 supports.
- **The refusal depends on the device, not the password.** With the same freshly
  typed password, a MacBook, an iPhone and a Honor/Huawei phone join. Nathan's
  phone, several other Android phones and both ESP8266 boards do not.
- **Existing ESP8266 nodes still connect:** the Waterworks fan box (also an
  ESP8266) stayed online on `bbh_iot` throughout.
- **"Manager" is the same router:** it comes from the same two access points, and
  it refused the boards too.

**Next step (for whoever administers the Huawei eKit network):** look at
`bbh_iot` in the eKit app and check:

1. The blacklist and the access-control/trust lists. Is e0:98:06:15:39:67, or a
   failing phone, listed there? Huawei puts a station on a dynamic blacklist after
   repeated failed handshakes.
2. The connection-failure log for e0:98:06:15:39:67: the reason the AP gives for
   refusing it.
3. Whether the 2.4 GHz radio has a client limit that has been reached. The
   ESP8266 is 2.4 GHz only.

Don't keep submitting the setup portal while this is open: every failed handshake
feeds the router's lockout.

## Resume onboarding (once the router accepts the board)

1. Plug in the board. `ls /dev/cu.usbserial-*` should show it. Confirm it is
   e0:98:06:15:39:67 with
   `~/.platformio/packages/tool-esptoolpy/esptool.py -p /dev/cu.usbserial-0001 read_mac`,
   using pio's Python. CP2102 port names repeat across boards.
2. `pio run -e alarm_app -t upload` (from this folder).
3. Start a serial logger **before** anyone opens the portal. Opening the port
   resets the board:
   `python .claude/skills/serial-monitor/monitor.py /dev/cu.usbserial-0001 0 --log Project11-Packhouse-Alarm/serial.log`
4. On a phone, join `ALARM-SETUP-E09806153967` (password: `setup_wifi_password`
   in `shared_libs/bbh_secrets.ini`, the setup network only). Open 192.168.4.1,
   pick `bbh_iot`, enter its password once, and leave the broker as 10.24.16.176.
5. The log shows the claim and a 6-digit claim code. Approve it in the IoT module
   (Devices → pending claims).
6. The **Siren** control appears on approval. Switch it and confirm the relay clicks
   and the log prints `siren -> ON`.

## Hardware

| Part | Detail |
| --- | --- |
| Controller | NodeMCU ESP8266 (CP2102), MAC e0:98:06:15:39:67, 4 MB flash, on `/dev/cu.usbserial-0001` |
| Relay board | 2-channel JQC-3FF-S-Z, 5 V coils (10 A 250 VAC contacts), optocoupled, **active-low** (IN LOW = relay pulled in) |
| Spare | NodeMCU 80:7d:3a:7c:d2:b1 also runs `alarm_app` and is otherwise healthy |

## Wiring

Control side (unplug USB first):

| Relay board pin | NodeMCU |
| --- | --- |
| VCC | Vin (USB 5 V), **not** 3V3: the coils will not pull in reliably on 3.3 V |
| GND | GND |
| IN1 | D1 (GPIO5) |
| IN2 | not connected (spare) |

Leave the blue JD-VCC jumper ON.

Siren side, on relay 1's screw block (K1). The middle terminal is COM. With
nothing powered, the outer terminal that has continuity to COM is NC; the other is
NO.

| From | To |
| --- | --- |
| Siren supply + | COM |
| NO | Siren + |
| Siren − | Siren supply − |

The siren needs its own supply; the NodeMCU cannot power it. With NO, the siren is
silent while the board is off, restarting or released, and sounds only when Siren
is switched on. A mains (230 V) siren must be wired by an electrician.

D1 is not a boot-strapping pin and stays quiet through a restart. Both builds write
IN HIGH (released) **before** `pinMode(OUTPUT)`. `pinMode(OUTPUT)` alone drives the
pin LOW, which pulls an active-low relay in until the next write. (Project7's
`fans_app` does not do this, so its `fan_2`/`fan_3` likely pull in for about
500 ms at boot; unfixed.)

## Firmware

- `selftest` (`src/main.cpp`): no network, no core. Serial commands at 115200:
  `r1 on|off`, `all off`, `status`; replies `relay1: ON|OFF`. Nothing switches
  unless commanded.
- `alarm_app` (`src/alarm_app.cpp`, default env): shared core, version
  `packhouse-alarm-0.1.0`.
  - Actuator `siren` (name "Siren", type `relay`), declared in the claim so it
    auto-registers on approval.
  - Sensor `siren_state`, unit `state` (the relay's commanded position, 0/1). It is
    needed because a claim must carry at least one canonical sensor.
  - The relay starts released (silent) at boot and holds its state through a
    Wi-Fi or broker outage.
  - 500 ms minimum gap between relay changes (as on the Waterworks fan box).
  - Setup Wi-Fi `ALARM-SETUP-<MAC>`; live broker 10.24.16.176:1883.
  - Factory reset: hold the onboard FLASH button (GPIO0) for 5 s. No core status
    LEDs (the onboard LED is active-low).
  - Adding a strobe on IN2 is one more `kChannels` line (D2 = GPIO4).

## Relay test page

`tools/relay-control.html` drives the `selftest` firmware over USB, so it works
without Wi-Fi. Open it in desktop Chrome or Edge, click **Connect to board**, and
pick the CP2102 port. It has **On**, **Off** and **Pulse 2 seconds** buttons and
shows the state the board reports back. Disconnecting sends `all off`, so the siren
is never left on. Close the page before any upload, because it holds the port.

## Bench notes

- A worn USB cable made the board drop off USB a couple of seconds after every
  reset. A new cable on the same desk adapter fixed it. If the port vanishes, try
  another cable first.
- Opening the serial port resets the board. Never open it while someone is partway
  through the setup portal.
