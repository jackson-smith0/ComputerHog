#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Restart the unit and save its boot log.

The ESP32-S3 console runs over its own USB port, which drops off the bus while the chip
restarts, so a serial terminal opened after a flash misses the first second of output.
This script restarts the chip the way esptool does (RTS pulse), then keeps reopening the
port until it is back and copies every line to the screen and to a log file.

  python3 tools/device/boot_log.py -p /dev/cu.usbmodem1101
  python3 tools/device/boot_log.py -p PORT --seconds 120 --no-reset

Stop early with Ctrl+C; the file keeps what was read.
"""
import argparse
import sys
import time


def reset(port_name, serial_mod, sleep=time.sleep):
    """esptool's HardReset for chips on their internal USB: hold RTS 0.2 s, release."""
    p = serial_mod.Serial(port_name)
    try:
        p.dtr = False
        p.rts = True
        sleep(0.2)
        p.rts = False
    finally:
        try:
            p.close()
        except Exception:  # the port may already be gone
            pass


def capture(port_name, serial_mod, out, seconds, clock=time.monotonic, sleep=time.sleep,
            echo=None):
    """Copy lines from the port to `out` for `seconds`, reopening it whenever it drops.
    Returns the number of lines written."""
    deadline = clock() + seconds
    lines = 0
    while clock() < deadline:
        try:
            p = serial_mod.Serial(port_name, 115200, timeout=0.2)
        except (OSError, serial_mod.SerialException):
            sleep(0.1)
            continue
        try:
            while clock() < deadline:
                raw = p.readline()
                if not raw:
                    continue
                text = raw.decode("utf-8", "replace").rstrip("\r\n")
                out.write(text + "\n")
                out.flush()
                if echo:
                    echo(text)
                lines += 1
        except (OSError, serial_mod.SerialException):
            sleep(0.1)  # the unit restarted or was unplugged: wait and reopen
        finally:
            try:
                p.close()
            except Exception:
                pass
    return lines


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("-p", "--port", required=True)
    ap.add_argument("--seconds", type=float, default=60, help="how long to record (default 60)")
    ap.add_argument("--out", help="log file (default boot-<date>-<time>.log)")
    ap.add_argument("--no-reset", action="store_true", help="do not restart the unit first")
    a = ap.parse_args()
    try:
        import serial  # pyserial, installed with esptool
    except ImportError:
        sys.exit("pyserial is missing: pip install -r tools/device/requirements.txt")

    path = a.out or time.strftime("boot-%Y%m%d-%H%M%S.log")
    if not a.no_reset:
        try:
            reset(a.port, serial)
        except (OSError, serial.SerialException) as e:
            sys.exit(f"cannot open {a.port}: {e}")
    print(f"recording {a.seconds:.0f} s to {path} (Ctrl+C stops early)", flush=True)
    with open(path, "w") as out:
        try:
            n = capture(a.port, serial, out, a.seconds, echo=lambda s: print(s, flush=True))
        except KeyboardInterrupt:
            n = None
    print(f"\nsaved {path}" + ("" if n is None else f" ({n} lines)"))
    if n == 0:
        print("nothing was received: check the port name with  ls /dev/cu.usbmodem*")


if __name__ == "__main__":
    main()
