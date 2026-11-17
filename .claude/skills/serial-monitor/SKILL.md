---
name: serial-monitor
description: >-
  Start reading a microcontroller's serial output as soon as the user plugs a
  board in, says it is connected, or says a board "isn't working", "won't boot",
  "only flashes", or asks "can you get a reading". Covers finding the port,
  freeing it, a reset-and-capture read at 115200, the 74880 ESP8266 boot-ROM
  fallback, esptool flash checks, and a background logger. Use it for the ESP32,
  ESP32-C3 and ESP8266 boards in this workspace.
---

# Serial monitor on plug-in

A skill fires when the user mentions plugging a board in. It does not fire on
the USB event itself, so whenever a board is mentioned, run this first,
before reasoning about firmware.

## 1. Find the board

```bash
ls /dev/cu.usb*
ioreg -p IOUSB -l -w0 | grep -E '"USB Product Name"|idVendor|idProduct'
```
VID/PID are decimal: 4292/60000 = CP2102 (NodeMCU ESP8266 or ESP32 DevKit), 6790/29987 = CH340, 12346/4097 = ESP32-C3 native USB.
If no `/dev/cu.usb*` port appears, it's the cable (charge-only or worn) or the
board has no power. A NodeMCU has no power LED.
Match the port to a project through `upload_port` in the Project's `platformio.ini`
and the MAC in the auto-memory notes.

## 2. Free the port

`lsof /dev/cu.usbserial-XXXX`. The usual holder is Chrome Web Serial
(`tools/temperature-monitor.html`) or an old background logger. Don't kill the
user's browser tab without asking.

## 3. Capture

```bash
PY=$(head -1 "$(which pio)" | sed 's/^#!//')   # Homebrew pio's Python has pyserial
$PY .claude/skills/serial-monitor/monitor.py                       # list ports
$PY .claude/skills/serial-monitor/monitor.py /dev/cu.usbserial-0001 30
```
This resets the board, reads at 115200 and prints the result. If the output is
short or garbled, it re-reads the ESP8266 boot ROM at 74880 and decodes it:
- `boot mode:(3,x)` followed by `load 0x...` lines, then silence: the app starts but prints nothing. Check `Serial.begin` speed.
- `boot mode:(3,x)` and NOTHING after it: the ROM can't read the SPI flash. Go to step 4.
- `boot mode:(1,x)`: GPIO0 is held low, so the chip is in download mode.
- `rst cause:4` repeating: the watchdog is boot-looping. Read the app output above it.

## 4. Ask the chip directly (read-only)

```bash
E=~/.platformio/packages/tool-esptoolpy/esptool.py    # v3.0, underscore syntax
$PY $E --chip esp8266 -p /dev/cu.usbserial-0001 flash_id          # or --chip esp32
$PY $E --chip esp8266 -p /dev/cu.usbserial-0001 --no-stub flash_id
```
The v5 binary `~/.platformio/packages/tool-esptool/esptool` also exists and uses
hyphen syntax (`flash-id`, `--before default-reset`).
If the MAC reads but `flash_id` times out with both stub and `--no-stub`, the
chip is alive but its flash is unreachable. Don't erase or reflash; it can't
work. Have the user unplug, remove every wire from the terminals, and retry.
- Works bare: it's wiring. Look for a wire or stray strand in SD0-SD3/CMD/CLK (the flash pins, next to GND/3V3 on a NodeMCU, and SD2 sits where D2 is expected), or a DS18B20 with red/black swapped (it gets hot and drags 3V3 down).
- Works bare, and the terminal wiring looks right: check that the board isn't seated ROTATED 180° in the screw adapter. The NodeMCU's printed pin names must match the terminal labels (its USB goes at the adapter's Vin end). Rotated, the adapter's 3V3/GND/D2 terminals land on GND/CLK/RST (Inverter Room, 2026-11-16).
- Still fails bare: the module is dead. Flash the same env to a spare board; it onboards as a new device.

## 5. Watching a running board

Opening the port resets ESP32 and CP2102 NodeMCU boards, even with DTR/RTS low.
Never open it while the user is in the setup portal on their phone. For long
watches, open it once with the logger in the background and tail the file:
```bash
$PY .claude/skills/serial-monitor/monitor.py /dev/cu.usbserial-0001 0 --log ProjectN-.../serial.log
```
(`**/serial.log` is gitignored.) Stop the logger before any `pio run -t upload`.
A failed upload can leave an ESP8266 stuck in download mode.

On Project1's esp32dev, the reset button is GPIO0, and a reader holding DTR low can
factory-reset it. `monitor.py` keeps DTR low (False = GPIO0 high), which is safe.
