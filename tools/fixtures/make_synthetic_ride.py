#!/usr/bin/env python3
"""Write a deterministic 30-minute synthetic ride as GPX to stdout.

1 Hz from 2026-06-14T07:00:00Z at 45.0 N 7.0 E, heading due north. Segments:
  0-600 s     flat     8 m/s   200 W  HR 140  90 rpm   elevation 300 m
  600-1200 s  climb    5 m/s   280 W  HR 160  80 rpm   +0.2 m/s to 420 m
  1200-1260 s stopped  0 m/s     0 W  HR 120   0 rpm
  1260-1800 s descent 10 m/s   100 W  HR 130  85 rpm   back down to 300 m
Totals: 13 200 m, 120 m ascent, 120 m descent.
"""
import math
from datetime import datetime, timedelta, timezone

R = 6371008.8
START = datetime(2026, 6, 14, 7, 0, 0, tzinfo=timezone.utc)
LAT0, LON0 = 45.0, 7.0

def segment(i):
    if i < 600:
        return 8.0, 200, 140, 90
    if i < 1200:
        return 5.0, 280, 160, 80
    if i < 1260:
        return 0.0, 0, 120, 0
    return 10.0, 100, 130, 85

def elevation(i):
    if i <= 600:
        return 300.0
    if i <= 1200:
        return 300.0 + 0.2 * (i - 600)
    if i <= 1260:
        return 420.0
    return 420.0 - 120.0 * (i - 1260) / 540.0

def main():
    out = ['<?xml version="1.0" encoding="UTF-8"?>',
           '<gpx version="1.1" creator="ComputerHog synthetic fixture" '
           'xmlns="http://www.topografix.com/GPX/1/1" '
           'xmlns:gpxtpx="http://www.garmin.com/xmlschemas/TrackPointExtension/v1">',
           '  <trk><name>Synthetic ride</name><trkseg>']
    dist = 0.0
    for i in range(1801):
        _, power, hr, cad = segment(i)
        lat = LAT0 + math.degrees(dist / R)
        t = (START + timedelta(seconds=i)).strftime('%Y-%m-%dT%H:%M:%SZ')
        out.append(
            f'    <trkpt lat="{lat:.9f}" lon="{LON0:.9f}"><ele>{elevation(i):.2f}</ele>'
            f'<time>{t}</time><extensions><power>{power}</power><gpxtpx:TrackPointExtension>'
            f'<gpxtpx:atemp>18</gpxtpx:atemp><gpxtpx:hr>{hr}</gpxtpx:hr>'
            f'<gpxtpx:cad>{cad}</gpxtpx:cad></gpxtpx:TrackPointExtension></extensions></trkpt>')
        dist += segment(i)[0]
    out.append('  </trkseg></trk>')
    out.append('</gpx>')
    print('\n'.join(out))

if __name__ == '__main__':
    main()
