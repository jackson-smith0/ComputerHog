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
    """Each open() takes the next entry of `script`: an exception class to raise on open,
    or a list of lines to read, where an exception entry is raised by readline()."""

    class SerialException(OSError):
        pass

    def __init__(self, script):
        self.script = list(script)
        self.opened = []
        self.signals = []
        mod = self

        class Serial:
            def __init__(self, name, *args, **kw):
                mod.opened.append(name)
                step = mod.script.pop(0) if mod.script else []
                if isinstance(step, type):
                    raise step("gone")
                self.lines = list(step)

            @property
            def dtr(self):
                return None

            @dtr.setter
            def dtr(self, v):
                mod.signals.append(("dtr", v))

            @property
            def rts(self):
                return None

            @rts.setter
            def rts(self, v):
                mod.signals.append(("rts", v))

            def readline(self):
                if not self.lines:
                    return b""
                item = self.lines.pop(0)
                if isinstance(item, type):
                    raise item("dropped")
                return item

            def close(self):
                pass

        self.Serial = Serial


class BootLog(unittest.TestCase):
    def test_reset_pulses_rts_with_dtr_low(self):
        mod = FakeSerialModule([[]])
        boot_log.reset("/dev/x", mod, sleep=lambda s: None)
        self.assertEqual(mod.signals, [("dtr", False), ("rts", True), ("rts", False)])

    def test_keeps_reopening_until_the_port_is_back(self):
        E = FakeSerialModule.SerialException
        mod = FakeSerialModule([E, OSError, E, [b"I (25) boot: ESP-IDF v5.4.2\r\n", b"psram ok\n"]])
        clock = FakeClock()
        out = io.StringIO()
        n = boot_log.capture("/dev/x", mod, out, 5, clock=clock.now, sleep=clock.sleep)
        self.assertEqual(n, 2)
        self.assertEqual(out.getvalue(), "I (25) boot: ESP-IDF v5.4.2\npsram ok\n")
        self.assertGreaterEqual(len(mod.opened), 4)

    def test_a_restart_mid_log_keeps_both_halves(self):
        E = FakeSerialModule.SerialException
        mod = FakeSerialModule([[b"before\n", E], E, [b"after\n"]])
        clock = FakeClock()
        out = io.StringIO()
        n = boot_log.capture("/dev/x", mod, out, 5, clock=clock.now, sleep=clock.sleep)
        self.assertEqual((n, out.getvalue()), (2, "before\nafter\n"))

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
