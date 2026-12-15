#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Restart the unit and save its boot log.

The ESP32-S3 console runs over its own USB port, which drops off the bus while the chip
restarts. This script restarts the chip with an RTS pulse (the line wired to EN on the
chip's USB serial bridge), keeps reopening the port until it is back, and copies every
line it receives to the screen and to a log file. Output the chip writes before the port
is open again (ROM and early bootloader lines) is lost, because the chip drops console
output while nobody reads; the app's own log lines come later and are kept.

The port is always opened with DTR and RTS both off. A plain open() in pyserial raises
DTR and then RTS, which on the ESP32-S3 USB bridge is the walk into ROM download mode.

  python3 tools/device/boot_log.py -p /dev/cu.usbmodem1101
  python3 tools/device/boot_log.py -p PORT --seconds 120 --no-reset

If the log shows "waiting for download", switch the unit off and on, then run the script
again with --no-reset. Stop early with Ctrl+C; the file keeps what was read.
"""
import argparse
import sys
import time


def open_port(serial_mod, port_name):
    """Open with DTR and RTS deasserted, the way esptool does, so opening never sets
    the chip's download flag."""
    p = serial_mod.Serial()
    p.port = port_name
    p.baudrate = 115200
    p.timeout = 0.2
    p.exclusive = True  # a forgotten terminal on the same port fails loudly
    p.dtr = False
    p.rts = False
    p.open()
    return p


def _quiet(fn, serial_mod):
    """Run fn, ignoring the port dropping off the bus. Returns the error, if any."""
    try:
        fn()
    except (OSError, serial_mod.SerialException) as e:
        return e
    return None


def reset(port_name, serial_mod, sleep=time.sleep, warn=print):
    """Pulse RTS with DTR held low: EN low for 0.2 s, IO0 high, so the chip runs its app.
    Only the open may fail; the port can vanish as soon as the reset is asserted."""
    p = open_port(serial_mod, port_name)

    def assert_reset():
        p.rts = True

    def release():
        p.rts = False

    err = _quiet(assert_reset, serial_mod)
    if err is not None:
        warn(f"warning: could not restart the unit ({err}); recording anyway")
    sleep(0.2)
    _quiet(release, serial_mod)
    _quiet(p.close, serial_mod)


def capture(port_name, serial_mod, out, seconds, clock=time.monotonic, sleep=time.sleep,
            echo=None):
    """Copy lines from the port to `out` for `seconds`, reopening it whenever it drops.
    Returns the number of lines written."""
    deadline = clock() + seconds
    lines = 0
    buf = b""

    def emit(raw):
        nonlocal lines
        text = raw.decode("utf-8", "replace").rstrip("\r")
        out.write(text + "\n")
        out.flush()
        if echo:
            echo(text)
        lines += 1

    while clock() < deadline:
        try:
            p = open_port(serial_mod, port_name)
        except (OSError, serial_mod.SerialException):
            sleep(0.1)
            continue
        try:
            while clock() < deadline:
                buf += p.read(256)
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    emit(line)
        except (OSError, serial_mod.SerialException):
            if buf:  # keep the old boot's unfinished line apart from the new boot's first
                emit(buf)
                buf = b""
            sleep(0.1)  # the unit restarted or was unplugged: wait and reopen
        finally:
            _quiet(p.close, serial_mod)
    if buf:
        emit(buf)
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
    with open(path, "w", encoding="utf-8") as out:
        try:
            n = capture(a.port, serial, out, a.seconds, echo=lambda s: print(s, flush=True))
        except KeyboardInterrupt:
            n = None
    print(f"\nsaved {path}" + ("" if n is None else f" ({n} lines)"))
    if n == 0:
        print("nothing was received: check the port name with  ls /dev/cu.usbmodem*")


if __name__ == "__main__":
    main()
