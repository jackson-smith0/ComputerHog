#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Checks battery_report.py on made-up power logs in the firmware's CSV format."""

import io
import os
import sys
import tempfile
from contextlib import redirect_stdout

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import battery_report  # noqa: E402

HEADER = ("uptime_s,utc_s,battery_mv,battery_pct,charge_status,charging,ride,screen_on,brightness_pct,"
          "cpu_max_mhz,cpu_min_mhz,gnss_fix,sats,wifi_on,ble_links,map_redraws,map_busy_ms,"
          "free_internal_kb,min_free_internal_kb,free_psram_kb\n")


def line(t, mv, pct, charging=0, ride="running", busy=600):
    return f"{t},1797000000,{mv},{pct},{0 if charging else 3},{charging},{ride},1,60,240,80,1,10,0,2,3,{busy},90,70,6000\n"


def run(args):
    out = io.StringIO()
    with redirect_stdout(out):
        code = battery_report.main(args)
    return code, out.getvalue()


def main():
    with tempfile.TemporaryDirectory() as d:
        # Three hours on battery falling 5% an hour, then the charger, then a short stretch.
        text = HEADER
        for m in range(0, 181):
            text += line(m * 60, 4100 - m, 90 - m // 12)
        text += line(181 * 60, 4150, 75, charging=1)
        for m in range(182, 190):
            text += line(m * 60, 4140, 75)
        text += "11000,17970"  # cut short by a flat battery
        with open(os.path.join(d, "power-0003.csv"), "w") as f:
            f.write(text)
        with open(os.path.join(d, "notes.txt"), "w") as f:
            f.write("not a log")

        code, out = run([d])
        assert code == 0, code
        assert out.count("power-0003.csv:") == 1, out  # the 8-minute stretch is left out
        assert "3.0 h on battery, 90% to 75%" in out, out
        assert "falls 5.0% an hour" in out, out
        assert "about 20.1 h from full, 18.1 h from 90%" in out, out  # the % falls in whole steps
        assert "clock 80-240 MHz" in out, out
        assert "riding 100%" in out, out
        assert "map drawing 1.0% of the time" in out, out

        code, out = run([d, "--min-minutes", "5"])
        assert out.count("power-0003.csv:") == 2, out
        assert "under 2 hours" in out, out

        code, out = run([os.path.join(d, "power-0003.csv"), "--min-minutes", "500"])
        assert "no stretch on battery" in out, out

        empty = os.path.join(d, "empty")
        os.mkdir(empty)
        assert run([empty])[0] == 1
    print("battery_report ok")


if __name__ == "__main__":
    main()
