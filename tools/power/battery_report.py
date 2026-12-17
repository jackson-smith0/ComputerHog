#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Battery life from the unit's power logs (computerhog/power/power-NNNN.csv).

Each file covers one start of the unit, a line a minute (core/power/power_log.hpp). This finds
the stretches on battery (charger out) and, for each one at least --min-minutes long, prints how
fast the battery fell and how many hours a full charge would last at that rate, next to what the
unit was doing.

  python3 tools/power/battery_report.py /Volumes/CC700/computerhog/power
  python3 tools/power/battery_report.py power-0007.csv power-0008.csv

Only the Python standard library is needed.
"""

import argparse
import csv
import os
import sys
from dataclasses import dataclass, field


@dataclass
class Stretch:
    file: str
    rows: list = field(default_factory=list)

    def minutes(self):
        return (self.rows[-1]["uptime_s"] - self.rows[0]["uptime_s"]) / 60.0


def _int(v):
    return int(v) if v not in ("", None) else None


def read_log(path):
    rows = []
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            try:
                row = {
                    "uptime_s": int(r["uptime_s"]),
                    "battery_mv": _int(r["battery_mv"]),
                    "battery_pct": _int(r["battery_pct"]),
                    "charging": r["charging"] == "1",
                    "ride": r["ride"],
                    "screen_on": r["screen_on"] == "1",
                    "brightness_pct": int(r["brightness_pct"]),
                    "cpu_max_mhz": int(r["cpu_max_mhz"]),
                    "cpu_min_mhz": int(r["cpu_min_mhz"]),
                    "gnss_fix": r["gnss_fix"] == "1",
                    "wifi_on": r["wifi_on"] == "1",
                    "ble_links": int(r["ble_links"]),
                    "map_busy_ms": int(r["map_busy_ms"]),
                }
            except (KeyError, ValueError, TypeError):
                continue  # a line cut short by a flat battery
            rows.append(row)
    return rows


def stretches(path, rows):
    """Runs of rows on battery that have a battery reading."""
    out, cur = [], None
    for r in rows:
        on_battery = not r["charging"] and r["battery_pct"] is not None
        if on_battery:
            if cur is None:
                cur = Stretch(os.path.basename(path))
            cur.rows.append(r)
        elif cur is not None:
            out.append(cur)
            cur = None
    if cur is not None:
        out.append(cur)
    return out


def slope_per_hour(rows, key):
    """Least-squares slope of `key` against time, per hour."""
    pts = [(r["uptime_s"] / 3600.0, r[key]) for r in rows if r[key] is not None]
    if len(pts) < 2:
        return None
    n = len(pts)
    mx = sum(p[0] for p in pts) / n
    my = sum(p[1] for p in pts) / n
    sxx = sum((p[0] - mx) ** 2 for p in pts)
    if sxx == 0:
        return None
    return sum((p[0] - mx) * (p[1] - my) for p in pts) / sxx


def share(rows, pred):
    return 100.0 * sum(1 for r in rows if pred(r)) / len(rows)


def describe(s):
    rows = s.rows
    first, last = rows[0], rows[-1]
    hours = s.minutes() / 60.0
    pct_rate = slope_per_hour(rows, "battery_pct")
    mv_rate = slope_per_hour(rows, "battery_mv")
    full = 100.0 / -pct_rate if pct_rate is not None and pct_rate < 0 else None
    left = first["battery_pct"] / -pct_rate if full else None
    map_busy = sum(r["map_busy_ms"] for r in rows) / 1000.0 / max(1.0, hours * 3600) * 100
    clock = (f"{first['cpu_min_mhz']}-{first['cpu_max_mhz']} MHz"
             if first["cpu_min_mhz"] != first["cpu_max_mhz"] else f"fixed {first['cpu_max_mhz']} MHz")
    lines = [
        f"{s.file}: {hours:.1f} h on battery, {first['battery_pct']}% to {last['battery_pct']}%"
        + (f", {first['battery_mv']} to {last['battery_mv']} mV"
           if first["battery_mv"] is not None and last["battery_mv"] is not None else ""),
        "  falls "
        + (f"{-pct_rate:.1f}% an hour" if pct_rate is not None else "(not enough readings)")
        + (f", {-mv_rate:.0f} mV an hour" if mv_rate is not None else "")
        + (f": about {full:.1f} h from full, {left:.1f} h from {first['battery_pct']}%" if full else ""),
        f"  clock {clock}; screen on {share(rows, lambda r: r['screen_on']):.0f}% of the time,"
        f" brightness {sum(r['brightness_pct'] for r in rows) / len(rows):.0f}%;"
        f" riding {share(rows, lambda r: r['ride'] in ('running', 'autopaused', 'paused')):.0f}%;"
        f" GPS fix {share(rows, lambda r: r['gnss_fix']):.0f}%;"
        f" Wi-Fi {share(rows, lambda r: r['wifi_on']):.0f}%;"
        f" sensors {sum(r['ble_links'] for r in rows) / len(rows):.1f};"
        f" map drawing {map_busy:.1f}% of the time",
    ]
    if hours < 2:
        lines.append("  (under 2 hours: the battery percentage moves in steps, so treat the rate as rough)")
    return "\n".join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="+", help="power-NNNN.csv files or the folder holding them")
    ap.add_argument("--min-minutes", type=float, default=20, help="shortest stretch to report (default 20)")
    args = ap.parse_args(argv)

    files = []
    for p in args.paths:
        if os.path.isdir(p):
            files += sorted(os.path.join(p, n) for n in os.listdir(p)
                            if n.startswith("power-") and n.endswith(".csv"))
        else:
            files.append(p)
    if not files:
        print("no power-NNNN.csv files found", file=sys.stderr)
        return 1

    reported = 0
    for path in files:
        for s in stretches(path, read_log(path)):
            if len(s.rows) >= 2 and s.minutes() >= args.min_minutes:
                print(describe(s))
                print()
                reported += 1
    if reported == 0:
        print(f"no stretch on battery of {args.min_minutes:g} minutes or more in {len(files)} file(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
