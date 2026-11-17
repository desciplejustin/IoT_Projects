"""Bench serial monitor for the BBH IoT boards (ESP32 / ESP32-C3 / ESP8266).

Run it with PlatformIO's own Python (it has pyserial):
  PY=$(head -1 "$(which pio)" | sed 's/^#!//')
  $PY .claude/skills/serial-monitor/monitor.py                     # list ports
  $PY .claude/skills/serial-monitor/monitor.py /dev/cu.usbserial-0001 30
  $PY .claude/skills/serial-monitor/monitor.py /dev/cu.usbserial-0001 0 --log Project7-Waterworks-Fans/serial.log

Capture mode resets the board (RTS -> RST, GPIO0 kept high), reads at 115200
for N seconds and prints it. If the app printed little or only garbage, it
re-reads the boot ROM at 74880 baud (ESP8266) and decodes it.

--log mode (secs = 0 means forever): opens the port ONCE and appends timestamped
lines to the file. Run it in the background and tail the file; stop it before
any upload.
"""
import glob, sys, time

import serial

ROM_HINTS = {
    "boot mode:(3,": "flash boot (normal straps)",
    "boot mode:(1,": "UART download mode: GPIO0 held LOW at reset (FLASH button / D3 wiring)",
    "rst cause:2": "external reset (RST pin / serial port open)",
    "rst cause:4": "watchdog reset (firmware hung)",
    "rst cause:1": "power-on",
}


def list_ports():
    ports = sorted(glob.glob("/dev/cu.usb*"))
    print("Serial ports:", ", ".join(ports) or "none (no board, or a charge-only cable)")


def open_and_reset(port, baud):
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, baud, 0.2
    s.dtr = False
    s.rts = False
    s.open()
    s.dtr = False  # GPIO0 high -> normal boot, never download mode
    s.rts = True
    time.sleep(0.15)
    s.rts = False
    return s


def capture(port, baud, secs):
    s = open_and_reset(port, baud)
    t0, buf = time.time(), b""
    while time.time() - t0 < secs:
        try:
            buf += s.read(4096)
        except serial.SerialException:
            buf += f"\n[USB disconnected after {time.time() - t0:.0f}s: unplugged, bad cable, or power dip]\n".encode()
            break
    try:
        s.close()
    except Exception:
        pass
    return buf


def printable_ratio(b):
    if not b:
        return 0.0
    return sum(32 <= c < 127 or c in (9, 10, 13) for c in b) / len(b)


def main():
    args = sys.argv[1:]
    if not args:
        list_ports()
        return
    port = args[0]
    secs = float(args[1]) if len(args) > 1 else 30
    if "--log" in args:
        path = args[args.index("--log") + 1]
        s = open_and_reset(port, 115200)
        t0, line = time.time(), b""
        with open(path, "a", buffering=1) as f:
            f.write(f"--- {time.strftime('%Y-%m-%d %H:%M:%S')} logger opened {port} ---\n")
            while not secs or time.time() - t0 < secs:
                try:
                    chunk = s.read(4096)
                except serial.SerialException:
                    # USB dropped (unplugged, bad cable, or the board browned out).
                    # Note it and wait for the port to come back, then carry on;
                    # a drop and its timing are often the very thing being diagnosed.
                    f.write(f"{time.strftime('%H:%M:%S')} [USB disconnected]\n")
                    try:
                        s.close()
                    except Exception:
                        pass
                    while True:  # the port can vanish again mid-open: keep trying
                        while not glob.glob(port):
                            time.sleep(0.5)
                        time.sleep(1.0)
                        try:
                            s = serial.Serial()
                            s.port, s.baudrate, s.timeout = port, 115200, 0.2
                            s.dtr = False
                            s.rts = False
                            s.open()
                            break
                        except (serial.SerialException, OSError):
                            continue
                    f.write(f"{time.strftime('%H:%M:%S')} [USB back; reopened {port}]\n")
                    line = b""
                    continue
                for c in chunk:
                    if c == 10:
                        txt = line.decode("utf-8", "replace").rstrip("\r")
                        f.write(f"{time.strftime('%H:%M:%S')} {txt}\n")
                        line = b""
                    else:
                        line += bytes([c])
        return

    buf = capture(port, 115200, secs)
    text = buf.decode("utf-8", "replace")
    print(text)
    print(f"[115200: {len(buf)} bytes in {secs:.0f}s, {printable_ratio(buf):.0%} printable]")
    if len(buf) < 300 or printable_ratio(buf) < 0.8:
        rom = capture(port, 74880, 6).decode("ascii", "replace")
        print("\n[little or no app output; boot ROM at 74880:]")
        print(rom.strip() or "(nothing: no power, wrong port, or not an ESP8266)")
        for k, v in ROM_HINTS.items():
            if k in rom:
                print(f"  -> {k}: {v}")
        if "boot mode:(3," in rom and "load 0x" not in rom:
            print("  -> ROM stopped before 'load 0x...': the SPI flash is not answering.\n"
                  "     Run esptool flash_id. If it times out, it's hardware (wiring on the\n"
                  "     SD0-SD3/CMD/CLK pins, a sagging 3V3, or a dead module), not firmware.")


if __name__ == "__main__":
    main()
