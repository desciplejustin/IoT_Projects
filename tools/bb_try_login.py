#!/usr/bin/env python3
"""
bb_try_login.py — try passwords YOU already know against a BeagleBone's
serial login prompt, over the USB cable.

What it is / is not
-------------------
* It talks ONLY to the local USB serial port of the board in your hand.
  It never touches the network, so it cannot reach the live board at
  10.24.16.176. One physical board, the one on your desk.
* It reads your candidate words from a file that you create and keep.
  This script — and the person who wrote it — never sees them.
* It expands each word with the tricks you described (capitalisation +
  o/0 and e/3 swaps), tries each over serial, and stops at the first that
  logs in. The winner is written to a file (chmod 600); it is NEVER printed.

Before you run it
-----------------
1. Take the microSD card OUT of the board and power it from USB, so it
   boots its built-in system and shows a `login:` prompt on serial.
2. Create your secrets file (default: ~/bb-secrets.txt). One entry per line:
       # lines starting with # are ignored
       user: debian            # a username to try (repeatable; default debian)
       MyBaseWord              # a base password — gets expanded (case + 0/3)
       Another0ne              # another base password
       exact: Some!Exact!PW    # try this literally, no expansion
   Keep this file to yourself. It is outside the git repo by default.

Run it (nothing prints your passwords):
    PY=/private/tmp/.../snag-venv/bin/python   # any python3 with pyserial
    $PY tools/bb_try_login.py
    # or point at your own files/port:
    $PY tools/bb_try_login.py --secrets ~/bb-secrets.txt --found ~/bb-found.txt

When it finds one it says so and writes it to ~/bb-found.txt. Open that
file yourself to read the password.
"""
import argparse
import glob
import itertools
import os
import sys
import time

try:
    import serial
except ImportError:
    sys.exit("pyserial not installed for this python. Use a python that has it "
             "(e.g. the snag-venv one), or: pip install pyserial")

LEET = {"e": "3", "o": "0"}


def case_forms(word):
    """A small, sensible set of capitalisations (not every 2^n toggle)."""
    forms = {word, word.lower(), word.upper(), word.capitalize()}
    # also title-case across common separators
    if any(c in word for c in " -_"):
        forms.add(word.title())
    return forms


def leet_forms(word):
    """All combinations of swapping each e<->3 and o<->0 (both directions)."""
    # positions that can vary, each with its set of allowed chars
    choices = []
    for ch in word:
        low = ch.lower()
        if low in LEET:            # e or o  -> itself or its leet digit
            opts = {ch, LEET[low]}
        elif ch in ("3", "0"):     # already-leet digit -> itself or the letter
            back = "e" if ch == "3" else "o"
            opts = {ch, back, back.upper()}
        else:
            opts = {ch}
        choices.append(sorted(opts))
    out = set()
    # cap the explosion per word so a long word can't generate millions
    total = 1
    for c in choices:
        total *= len(c)
    if total > 20000:
        # too many leet positions; only swap all-or-nothing to stay sane
        a = "".join(LEET.get(c.lower(), c) for c in word)
        return {word, a}
    for combo in itertools.product(*choices):
        out.add("".join(combo))
    return out


def expand(base):
    out = set()
    for c in case_forms(base):
        out |= leet_forms(c)
    return out


def load_secrets(path):
    users, bases, exacts = [], [], []
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\n").rstrip("\r")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            low = line.strip().lower()
            if low.startswith("user:"):
                users.append(line.split(":", 1)[1].strip())
            elif low.startswith("exact:"):
                exacts.append(line.split(":", 1)[1])  # keep as-is, incl. spaces
            else:
                bases.append(line)
    if not users:
        users = ["debian"]
    # build candidate list, de-duplicated, order: exacts first then expansions
    seen = set()
    candidates = []
    for e in exacts:
        if e not in seen:
            seen.add(e); candidates.append(e)
    for b in bases:
        for v in sorted(expand(b)):
            if v not in seen:
                seen.add(v); candidates.append(v)
    return users, candidates


def find_port(explicit):
    if explicit:
        return explicit
    for pat in ("/dev/cu.usbmodemBBGW*", "/dev/cu.usbmodem*", "/dev/tty.usbserial*", "/dev/ttyUSB*"):
        hits = sorted(glob.glob(pat))
        if hits:
            return hits[0]
    return None


def read_for(ser, seconds, want=None):
    """Read until `want` substring appears or time runs out. Returns text."""
    end = time.time() + seconds
    buf = ""
    while time.time() < end:
        n = ser.in_waiting
        chunk = ser.read(n if n else 1)
        if chunk:
            buf += chunk.decode(errors="replace")
            if want and want in buf:
                return buf
        else:
            time.sleep(0.05)
    return buf


def get_login_prompt(ser, tries=3):
    for _ in range(tries):
        ser.write(b"\n")
        txt = read_for(ser, 3, want="login:")
        if "login:" in txt.lower():
            return True
    return False


def try_one(ser, user, password):
    """Return True on successful login, False on 'Login incorrect'."""
    if not get_login_prompt(ser):
        return None  # no prompt — board may not be at eMMC login
    ser.reset_input_buffer()
    ser.write((user + "\n").encode())
    read_for(ser, 3, want="assword")
    ser.write((password + "\n").encode())
    # login adds a delay before telling us; give it room
    txt = read_for(ser, 7)
    low = txt.lower()
    if "login incorrect" in low or "login:" in low:
        return False
    # success markers: a shell prompt, or the MOTD / last login line
    if any(m in txt for m in ("$", "#", "Last login", "Linux ", "@")):
        # confirm with a harmless command
        ser.write(b"\n")
        p = read_for(ser, 3)
        if "$" in p or "#" in p or "@" in p:
            return True
    # ambiguous; treat as not-yet-success but keep going
    return False


def main():
    ap = argparse.ArgumentParser(description="Try your own known passwords on a BeagleBone serial login.")
    ap.add_argument("--secrets", default=os.path.expanduser("~/bb-secrets.txt"),
                    help="file with your base words / users (default ~/bb-secrets.txt)")
    ap.add_argument("--found", default=os.path.expanduser("~/bb-found.txt"),
                    help="where to WRITE a match (default ~/bb-found.txt)")
    ap.add_argument("--port", default=None, help="serial port (auto-detect if omitted)")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--yes", action="store_true", help="skip the >500-candidate confirmation")
    args = ap.parse_args()

    if not os.path.exists(args.secrets):
        sys.exit(f"No secrets file at {args.secrets}. Create it first (see the header of this script).")

    users, candidates = load_secrets(args.secrets)
    port = find_port(args.port)
    if not port:
        sys.exit("No serial port found. Plug the board into USB (card removed) and retry, or pass --port.")

    total = len(users) * len(candidates)
    print(f"Port: {port}")
    print(f"Usernames: {len(users)}   password candidates: {len(candidates)}   attempts: {total}")
    print("(the passwords themselves are not shown)")
    if total > 500 and not args.yes:
        sys.exit("That's over 500 attempts and serial login is slow (~5s each). "
                 "Trim your secrets file or re-run with --yes.")

    try:
        ser = serial.Serial(port, args.baud, timeout=0.3)
    except Exception as e:
        sys.exit(f"Could not open {port}: {e}  (close any serial monitor using it)")

    time.sleep(0.3)
    if not get_login_prompt(ser):
        print("\nWARNING: no `login:` prompt seen. Make sure the SD card is OUT so the "
              "board boots its built-in system, then try again.")
    n = 0
    t0 = time.time()
    try:
        for user in users:
            for pw in candidates:
                n += 1
                res = try_one(ser, user, pw)
                if res is True:
                    with open(args.found, "w", encoding="utf-8") as f:
                        f.write(f"username={user}\npassword={pw}\n")
                    os.chmod(args.found, 0o600)
                    rate = n / max(1e-6, time.time() - t0)
                    print(f"\n*** MATCH on attempt {n} — user '{user}'. "
                          f"Saved to {args.found} (password NOT printed). ***")
                    ser.close()
                    return
                if n % 10 == 0:
                    print(f"  ...{n}/{total} tried", flush=True)
                time.sleep(0.2)
        print(f"\nNo match in {n} attempts. Add more words/variants to {args.secrets} and re-run.")
    except KeyboardInterrupt:
        print(f"\nStopped at attempt {n}.")
    finally:
        ser.close()


if __name__ == "__main__":
    main()
