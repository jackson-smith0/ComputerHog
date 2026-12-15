#!/usr/bin/env python3
"""tools/device/boot_log.py against a fake serial port that drops off during restart."""
import io
import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "device"))
import boot_log  # noqa: E402


class FakeClock:
    def __init__(self):
        self.t = 0.0

    def now(self):
        self.t += 0.01
        return self.t

    def sleep(self, s):
        self.t += s


class FakeSerialModule:
    """Models pyserial's line handling: Serial() with no port does not open, DTR and RTS
    default to on and are applied on open() (DTR first, then RTS), and later changes go
    to the open port. `lines` logs every (DTR, RTS) state the port goes through.

    Each open() takes the next entry of `script`: an exception class to raise on open,
    or a list of chunks for read(), where an exception class entry is raised by read()."""

    class SerialException(OSError):
        pass

    def __init__(self, script, fail_on=()):
        self.script = list(script)
        self.fail_on = set(fail_on)  # e.g. {("rts", False)}: raise when the line is set so
        self.lines = []
        self.opens = []
        mod = self

        class Serial:
            def __init__(self, port=None, *args, **kw):
                self.port, self._dtr, self._rts, self.is_open = port, True, True, False
                self.chunks = []
                if port is not None:
                    self.open()

            def open(self):
                mod.opens.append(self.port)
                step = mod.script.pop(0) if mod.script else []
                if isinstance(step, type):
                    raise step("gone")
                self.chunks = list(step)
                self.is_open = True
                mod.lines.append((self._dtr, mod_last_rts(self)))  # DTR applied first
                mod.lines.append((self._dtr, self._rts))

            def _set(self, name, v):
                if self.is_open and (name, v) in mod.fail_on:
                    raise mod.SerialException("device disconnected")
                setattr(self, "_" + name, v)
                if self.is_open:
                    mod.lines.append((self._dtr, self._rts))

            dtr = property(lambda self: self._dtr, lambda self, v: self._set("dtr", v))
            rts = property(lambda self: self._rts, lambda self, v: self._set("rts", v))

            def read(self, n):
                if not self.chunks:
                    return b""
                item = self.chunks.pop(0)
                if isinstance(item, type):
                    raise item("dropped")
                return item

            def close(self):
                self.is_open = False

        def mod_last_rts(port):
            # Before RTS is applied the line keeps its previous state; a fresh port is off.
            return mod.lines[-1][1] if mod.lines else False

        self.Serial = Serial


def entered_download_mode(lines):
    """The ESP32-S3 USB bridge walks into download mode when DTR goes high (IO0 low)
    while RTS is low, then RTS goes high. A plain restart never raises DTR."""
    return any(dtr for dtr, _ in lines)


class BootLog(unittest.TestCase):
    def test_the_fake_shows_that_a_plain_open_raises_dtr(self):
        mod = FakeSerialModule([[]])
        mod.Serial("/dev/x")
        self.assertTrue(entered_download_mode(mod.lines))

    def test_reset_pulses_rts_with_dtr_never_high(self):
        mod = FakeSerialModule([[]])
        boot_log.reset("/dev/x", mod, sleep=lambda s: None)
        self.assertFalse(entered_download_mode(mod.lines))
        self.assertIn((False, True), mod.lines)
        self.assertEqual(mod.lines[-1], (False, False))

    def test_the_port_vanishing_after_the_reset_is_not_an_error(self):
        mod = FakeSerialModule([[]], fail_on={("rts", False)})
        boot_log.reset("/dev/x", mod, sleep=lambda s: None, warn=lambda s: None)  # must not raise
        self.assertIn((False, True), mod.lines)

    def test_a_failed_reset_is_reported(self):
        mod = FakeSerialModule([[]], fail_on={("rts", True)})
        said = []
        boot_log.reset("/dev/x", mod, sleep=lambda s: None, warn=said.append)
        self.assertEqual(len(said), 1)
        self.assertIn("could not restart", said[0])

    def test_a_vanishing_port_is_not_reported(self):
        mod = FakeSerialModule([[]], fail_on={("rts", False)})
        said = []
        boot_log.reset("/dev/x", mod, sleep=lambda s: None, warn=said.append)
        self.assertEqual(said, [])

    def test_a_line_cut_by_a_restart_stays_apart_from_the_next(self):
        E = FakeSerialModule.SerialException
        mod = FakeSerialModule([[b"done\nhalf a li", E], [b"ESP-ROM:esp32s3\n"]])
        clock = FakeClock()
        out = io.StringIO()
        boot_log.capture("/dev/x", mod, out, 5, clock=clock.now, sleep=clock.sleep)
        self.assertEqual(out.getvalue(), "done\nhalf a li\nESP-ROM:esp32s3\n")

    def test_reset_fails_when_the_port_cannot_be_opened(self):
        mod = FakeSerialModule([FakeSerialModule.SerialException])
        with self.assertRaises(OSError):
            boot_log.reset("/dev/x", mod, sleep=lambda s: None)

    def test_recording_never_raises_dtr(self):
        E = FakeSerialModule.SerialException
        mod = FakeSerialModule([[b"a\n", E], E, [b"b\n"]])
        clock = FakeClock()
        boot_log.capture("/dev/x", mod, io.StringIO(), 5, clock=clock.now, sleep=clock.sleep)
        self.assertGreaterEqual(len(mod.opens), 3)
        self.assertFalse(entered_download_mode(mod.lines))

    def test_keeps_reopening_until_the_port_is_back(self):
        E = FakeSerialModule.SerialException
        mod = FakeSerialModule([E, OSError, E, [b"I (25) boot: ESP-IDF v5.4.2\r\n", b"psram ok\n"]])
        clock = FakeClock()
        out = io.StringIO()
        n = boot_log.capture("/dev/x", mod, out, 5, clock=clock.now, sleep=clock.sleep)
        self.assertEqual(n, 2)
        self.assertEqual(out.getvalue(), "I (25) boot: ESP-IDF v5.4.2\npsram ok\n")
        self.assertGreaterEqual(len(mod.opens), 4)

    def test_a_restart_mid_log_keeps_both_halves(self):
        E = FakeSerialModule.SerialException
        mod = FakeSerialModule([[b"before\n", E], E, [b"after\n"]])
        clock = FakeClock()
        out = io.StringIO()
        n = boot_log.capture("/dev/x", mod, out, 5, clock=clock.now, sleep=clock.sleep)
        self.assertEqual((n, out.getvalue()), (2, "before\nafter\n"))

    def test_a_line_split_across_reads_stays_whole(self):
        mod = FakeSerialModule([[b"I (310) hog: heap: int", b"ernal 300 KB\nnext", b" line\n"]])
        clock = FakeClock()
        out = io.StringIO()
        boot_log.capture("/dev/x", mod, out, 1, clock=clock.now, sleep=clock.sleep)
        self.assertEqual(out.getvalue(), "I (310) hog: heap: internal 300 KB\nnext line\n")

    def test_an_unfinished_last_line_is_kept(self):
        mod = FakeSerialModule([[b"done\npartial"]])
        clock = FakeClock()
        out = io.StringIO()
        n = boot_log.capture("/dev/x", mod, out, 1, clock=clock.now, sleep=clock.sleep)
        self.assertEqual((n, out.getvalue()), (2, "done\npartial\n"))

    def test_undecodable_bytes_do_not_stop_the_log(self):
        mod = FakeSerialModule([[b"\xff\xfeok\n"]])
        clock = FakeClock()
        out = io.StringIO()
        boot_log.capture("/dev/x", mod, out, 1, clock=clock.now, sleep=clock.sleep)
        self.assertTrue(out.getvalue().endswith("ok\n"))

    def test_stops_at_the_deadline_when_the_port_never_returns(self):
        mod = FakeSerialModule([FakeSerialModule.SerialException] * 1000)
        clock = FakeClock()
        n = boot_log.capture("/dev/x", mod, io.StringIO(), 2, clock=clock.now, sleep=clock.sleep)
        self.assertEqual(n, 0)
        self.assertLess(clock.t, 2.5)


if __name__ == "__main__":
    unittest.main()
