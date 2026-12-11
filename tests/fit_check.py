"""Decodes a FIT file with fitdecode (an independent parser) and prints a JSON summary.

Usage: python3 fit_check.py file.fit [--expect key=value ...]
Exit codes: 0 ok, 1 decode or expectation failure, 77 fitdecode not installed.
Expectations compare summary values: numbers within 1 %, or exactly for counts and strings.
"""
import json
import sys

try:
    import fitdecode
except ImportError:
    print("fitdecode not installed: skipping")
    sys.exit(77)


def summarize(path):
    counts = {}
    session = {}
    laps = []
    events = []
    file_id = {}
    records = []
    with fitdecode.FitReader(path, check_crc=fitdecode.CrcCheck.ENABLED) as fit:
        for frame in fit:
            if frame.frame_type != fitdecode.FIT_FRAME_DATA:
                continue
            counts[frame.name] = counts.get(frame.name, 0) + 1
            values = {f.name: f.value for f in frame.fields if f.value is not None}
            if frame.name == "session":
                session = values
            elif frame.name == "lap":
                laps.append(values)
            elif frame.name == "event":
                events.append(values)
            elif frame.name == "file_id":
                file_id = values
            elif frame.name == "record":
                records.append(values)
    out = {f"count.{k}": v for k, v in counts.items()}
    for k in ("type", "manufacturer", "product"):
        if k in file_id:
            out[f"file_id.{k}"] = str(file_id[k])
    for k in ("total_distance", "total_timer_time", "total_elapsed_time", "avg_power", "max_power",
              "normalized_power", "avg_heart_rate", "max_heart_rate", "avg_cadence", "total_ascent",
              "total_descent", "num_laps", "sport", "sub_sport", "avg_speed", "total_work",
              "training_stress_score", "intensity_factor"):
        if k in session:
            v = session[k]
            out[f"session.{k}"] = v if isinstance(v, (int, float)) else str(v)
    out["laps.timer"] = [round(l.get("total_timer_time", 0), 1) for l in laps]
    out["laps.trigger"] = [str(l.get("lap_trigger")) for l in laps]
    out["events"] = [f"{e.get('event')}:{e.get('event_type')}" for e in events]
    if records:
        out["record.first.position_lat"] = records[0].get("position_lat")
        out["record.first.altitude"] = records[0].get("altitude")
        out["record.last.distance"] = records[-1].get("distance")
        out["record.last.timestamp"] = str(records[-1].get("timestamp"))
    return out


def matches(actual, expected):
    if isinstance(actual, (int, float)) and not isinstance(actual, bool):
        e = float(expected)
        return abs(actual - e) <= max(abs(e) * 0.01, 1e-6)
    return str(actual) == expected


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    try:
        summary = summarize(sys.argv[1])
    except Exception as err:  # noqa: BLE001 - any decode error fails the check
        print(f"decode failed: {err}")
        return 1
    print(json.dumps(summary, indent=1, default=str))
    ok = True
    args = sys.argv[2:]
    for i, a in enumerate(args):
        if a == "--expect":
            key, _, value = args[i + 1].partition("=")
            if key not in summary or not matches(summary[key], value):
                print(f"expected {key}={value}, got {summary.get(key)}")
                ok = False
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
