#!/usr/bin/env python3
"""Write the deterministic navigation test fixtures into the folder given as argument.

The test route is built from straight legs starting at 45.5 N 122.65 W, stepped on the sphere
with a point every 10 m:

  leg  heading  length   turn at its end
  1      0      4400 m   right        (cue at  4400 m)
  2     90      3000 m   left         (cue at  7400 m)
  3      0      2500 m   slight right (cue at  9900 m)
  4     45      2500 m   sharp left   (cue at 12400 m)
  5    255      2000 m   u-turn       (cue at 14400 m)
  6     75       400 m   right        (cue at 14800 m)
  7    165      3000 m   left         (cue at 17800 m)
  8     75      3200 m   finish       (at 21000 m)

Elevation: 100 m, climb 1 from 1000 to 2200 m at 5% (+60 m), down 2% to 100 m, climb 2 from
10500 to 11200 m at 8% (+56 m), down 2% to 100 m, flat to the end.

Files:
  nav_route.gpx          Strava style: trkpt with ele, no time, no cues
  nav_route_cues.tcx     TCX course with CoursePoints (slight/sharp/u-turn told by Notes)
  nav_route_rwgps.gpx    RideWithGPS style: trkpt plus wpt cues with <type>
  nav_route_cues.json    the expected cue list
  nav_loop.gpx           5 km square loop that ends where it starts
  nav_flat_noele.gpx     3 km, one right turn, no elevation
  nav_ride.gpx           timed ride along the route at 8 m/s with one wrong turn at the
                         first left (300 m out and back) and 150 m ridden backwards on leg 7
  nav_route.fit          the same route as a FIT course (written by write_fit below)
"""
import json
import math
import os
import struct
import sys
from datetime import datetime, timedelta, timezone

R = 6371008.8
LAT0, LON0 = 45.5, -122.65
STEP = 10.0
NAME = "ComputerHog test route"

LEGS = [(0, 4400, "right"), (90, 3000, "left"), (0, 2500, "slight_right"),
        (45, 2500, "sharp_left"), (255, 2000, "u_turn"), (75, 400, "right"),
        (165, 3000, "left"), (75, 3200, "finish")]


def destination(lat, lon, bearing_deg, dist):
    """Point `dist` metres from (lat, lon) along `bearing_deg` on the sphere."""
    p1, l1, b, a = math.radians(lat), math.radians(lon), math.radians(bearing_deg), dist / R
    p2 = math.asin(math.sin(p1) * math.cos(a) + math.cos(p1) * math.sin(a) * math.cos(b))
    l2 = l1 + math.atan2(math.sin(b) * math.sin(a) * math.cos(p1), math.cos(a) - math.sin(p1) * math.sin(p2))
    return math.degrees(p2), math.degrees(l2)


def elevation(d):
    if d <= 1000:
        return 100.0
    if d <= 2200:
        return 100.0 + 0.05 * (d - 1000)
    if d <= 5200:
        return max(100.0, 160.0 - 0.02 * (d - 2200))
    if d <= 10500:
        return 100.0
    if d <= 11200:
        return 100.0 + 0.08 * (d - 10500)
    if d <= 14000:
        return max(100.0, 156.0 - 0.02 * (d - 11200))
    return 100.0


def build_route(legs, start=(LAT0, LON0)):
    """Points (lat, lon, dist) every STEP metres and the cue list [(dist, kind)]."""
    lat, lon = start
    pts = [(lat, lon, 0.0)]
    cues = []
    dist = 0.0
    for heading, length, turn in legs:
        for _ in range(int(round(length / STEP))):
            lat, lon = destination(lat, lon, heading, STEP)
            dist += STEP
            pts.append((lat, lon, dist))
        cues.append((dist, turn))
    return pts, cues


GPX_HEAD = ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<gpx version="1.1" creator="ComputerHog nav fixture" '
            'xmlns="http://www.topografix.com/GPX/1/1">\n')


def gpx(pts, name, with_ele=True, waypoints=""):
    out = [GPX_HEAD, waypoints, f"  <trk><name>{name}</name><trkseg>\n"]
    for lat, lon, d in pts:
        ele = f"<ele>{elevation(d):.1f}</ele>" if with_ele else ""
        out.append(f'    <trkpt lat="{lat:.7f}" lon="{lon:.7f}">{ele}</trkpt>\n')
    out.append("  </trkseg></trk>\n</gpx>\n")
    return "".join(out)


def point_at(pts, d):
    for lat, lon, pd in pts:
        if pd >= d - 1e-6:
            return lat, lon
    return pts[-1][0], pts[-1][1]


TCX_TYPES = {"right": ("Right", "Turn right"), "left": ("Left", "Turn left"),
             "slight_right": ("Right", "Slight right"), "sharp_left": ("Left", "Sharp left"),
             "u_turn": ("Generic", "U-turn"), "finish": ("Generic", "Finish")}
RWGPS_TYPES = {"right": "Right", "left": "Left", "slight_right": "Slight Right",
               "sharp_left": "Sharp Left", "u_turn": "U-Turn", "finish": "Generic"}


def tcx(pts, cues):
    out = ['<?xml version="1.0" encoding="UTF-8"?>\n'
           '<TrainingCenterDatabase xmlns="http://www.garmin.com/xmlschemas/'
           'TrainingCenterDatabase/v2">\n  <Courses><Course>\n'
           f"    <Name>{NAME}</Name>\n    <Track>\n"]
    for lat, lon, d in pts:
        out.append(f"      <Trackpoint><Position><LatitudeDegrees>{lat:.7f}</LatitudeDegrees>"
                   f"<LongitudeDegrees>{lon:.7f}</LongitudeDegrees></Position>"
                   f"<AltitudeMeters>{elevation(d):.1f}</AltitudeMeters>"
                   f"<DistanceMeters>{d:.1f}</DistanceMeters></Trackpoint>\n")
    out.append("    </Track>\n")
    for d, kind in cues:
        lat, lon = point_at(pts, d)
        ptype, notes = TCX_TYPES[kind]
        out.append(f"    <CoursePoint><Name>{notes[:10]}</Name><Position>"
                   f"<LatitudeDegrees>{lat:.7f}</LatitudeDegrees>"
                   f"<LongitudeDegrees>{lon:.7f}</LongitudeDegrees></Position>"
                   f"<PointType>{ptype}</PointType><Notes>{notes}</Notes></CoursePoint>\n")
    out.append("  </Course></Courses>\n</TrainingCenterDatabase>\n")
    return "".join(out)


def rwgps_waypoints(pts, cues):
    out = []
    for d, kind in cues:
        lat, lon = point_at(pts, d)
        name = TCX_TYPES[kind][1]
        out.append(f'  <wpt lat="{lat:.7f}" lon="{lon:.7f}"><name>{name}</name>'
                   f"<type>{RWGPS_TYPES[kind]}</type></wpt>\n")
    return "".join(out)


# --- the ride: follow the route at 8 m/s, with a wrong turn and a stretch backwards ---

def ride_path(pts):
    """Positions (lat, lon, route_dist) at 8 m/s, one per second."""
    dists = [d for _, _, d in pts]

    def at(d):
        d = max(0.0, min(dists[-1], d))
        i = min(int(d // STEP), len(pts) - 2)
        f = (d - dists[i]) / STEP
        return (pts[i][0] + (pts[i + 1][0] - pts[i][0]) * f,
                pts[i][1] + (pts[i + 1][1] - pts[i][1]) * f)

    out = []
    v = 8.0
    d = 0.0
    wrong_turn_done = False
    backwards_done = False
    while d < dists[-1]:
        if not wrong_turn_done and d >= 7400:
            # Miss the left at 7400 m: keep heading east 300 m, turn around, come back.
            clat, clon = at(7400)
            for s in list(range(8, 301, 8)) + list(range(300, -1, -8)):
                out.append((*destination(clat, clon, 90, s), 7400))
            wrong_turn_done = True
            d = 7400 + v
            continue
        if not backwards_done and d >= 16000:
            # Ride 152 m back along the route, then turn around again.
            for s in range(8, 153, 8):
                out.append((*at(16000 - s), 16000 - s))
            for s in range(152, 0, -8):
                out.append((*at(16000 - s), 16000 - s))
            backwards_done = True
        out.append((*at(d), d))
        d += v
    out.append((*at(dists[-1]), dists[-1]))
    return out


def ride_gpx(pts):
    start = datetime(2026, 7, 4, 8, 0, 0, tzinfo=timezone.utc)
    out = [GPX_HEAD, "  <trk><name>Nav test ride</name><trkseg>\n"]
    for i, (lat, lon, d) in enumerate(ride_path(pts)):
        t = (start + timedelta(seconds=i)).strftime("%Y-%m-%dT%H:%M:%SZ")
        out.append(f'    <trkpt lat="{lat:.7f}" lon="{lon:.7f}"><ele>{elevation(d):.1f}</ele>'
                   f"<time>{t}</time></trkpt>\n")
    out.append("  </trkseg></trk>\n</gpx>\n")
    return "".join(out)


# --- FIT course ---

def fit_crc(data, crc=0):
    table = [0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
             0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400]
    for b in data:
        tmp = table[crc & 0xF]
        crc = (crc >> 4) & 0x0FFF
        crc = crc ^ tmp ^ table[b & 0xF]
        tmp = table[crc & 0xF]
        crc = (crc >> 4) & 0x0FFF
        crc = crc ^ tmp ^ table[(b >> 4) & 0xF]
    return crc


# The FIT profile's course_point enum: 19 slight_left, 20 sharp_left, 21 slight_right, 22 sharp_right.
FIT_POINT_TYPES = {"right": 7, "left": 6, "slight_right": 21, "sharp_left": 20,
                   "u_turn": 23, "finish": 0}


def semi(deg):
    return int(round(deg * (2 ** 31) / 180.0))


def write_fit(pts, cues):
    body = bytearray()

    def define(local, global_num, fields, dev_fields=None):
        hdr = 0x40 | local | (0x20 if dev_fields else 0)
        body.extend(struct.pack("<BBBHB", hdr, 0, 0, global_num, len(fields)))
        for num, size, base in fields:
            body.extend(struct.pack("<BBB", num, size, base))
        if dev_fields:
            body.append(len(dev_fields))
            for num, size, idx in dev_fields:
                body.extend(struct.pack("<BBB", num, size, idx))

    t0 = 1120000000  # FIT time, any fixed value
    # file_id: type course (6)
    define(0, 0, [(0, 1, 0x00), (1, 2, 0x84), (4, 4, 0x86)])
    body.extend(struct.pack("<BBHI", 0, 6, 255, t0))
    # course: name (field 5, string 32)
    define(1, 31, [(5, 32, 0x07), (4, 1, 0x00)])
    body.extend(b"\x01" + NAME.encode().ljust(32, b"\0") + b"\x02")
    # record: timestamp, lat, lon, distance (cm), enhanced altitude; one developer field
    define(2, 20, [(253, 4, 0x86), (0, 4, 0x85), (1, 4, 0x85), (5, 4, 0x86), (78, 4, 0x86)],
           dev_fields=[(0, 2, 0)])
    # compressed-timestamp record (time offset in header): same fields minus the timestamp
    define(3, 20, [(0, 4, 0x85), (1, 4, 0x85), (5, 4, 0x86), (78, 4, 0x86)])
    for i, (lat, lon, d) in enumerate(pts):
        alt = int(round((elevation(d) + 500) * 5))
        if i == 1:
            # header bit 7: compressed timestamp, local message 3, offset 1 s
            body.extend(struct.pack("<Biiii", 0x80 | (3 << 5) | 1, semi(lat), semi(lon),
                                    int(d * 100), alt))
            continue
        body.extend(struct.pack("<BIiiII", 2, t0 + i, semi(lat), semi(lon), int(d * 100), alt))
        body.extend(b"\x00\x00")  # developer field value
    # course_point: timestamp, lat, lon, distance, type, name
    define(4, 32, [(1, 4, 0x86), (2, 4, 0x85), (3, 4, 0x85), (4, 4, 0x86), (5, 1, 0x00),
                   (6, 16, 0x07)])
    for d, kind in cues:
        lat, lon = point_at(pts, d)
        name = TCX_TYPES[kind][1].encode().ljust(16, b"\0")
        body.extend(struct.pack("<BIiiIB", 4, t0, semi(lat), semi(lon), int(d * 100),
                                FIT_POINT_TYPES[kind]) + name)
    header = struct.pack("<BBHI4s", 14, 0x10, 2132, len(body), b".FIT")
    header += struct.pack("<H", fit_crc(header))
    data = header + bytes(body)
    return data + struct.pack("<H", fit_crc(data))


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else "."
    pts, cues = build_route(LEGS)

    def write(name, text, mode="w"):
        with open(os.path.join(out_dir, name), mode, **({} if "b" in mode else {"newline": "\n"})) as f:
            f.write(text)

    write("nav_route.gpx", gpx(pts, NAME))
    write("nav_route_rwgps.gpx", gpx(pts, NAME, waypoints=rwgps_waypoints(pts, cues)))
    write("nav_route_cues.tcx", tcx(pts, cues))
    write("nav_route_cues.json",
          json.dumps([{"dist_m": d, "kind": k} for d, k in cues], indent=1) + "\n")
    write("nav_ride.gpx", ride_gpx(pts))
    write("nav_route.fit", write_fit(pts, cues), "wb")

    loop, _ = build_route([(0, 1250, "right"), (90, 1250, "right"), (180, 1250, "right"),
                           (270, 1250, "finish")], start=destination(LAT0, LON0, 225, 4243))
    write("nav_loop.gpx", gpx(loop, "Test loop"))
    flat, _ = build_route([(0, 1500, "right"), (90, 1500, "finish")], start=destination(LAT0, LON0, 90, 5000))
    write("nav_flat_noele.gpx", gpx(flat, "Flat no elevation", with_ele=False))


if __name__ == "__main__":
    main()
