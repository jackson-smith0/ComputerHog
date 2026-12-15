#!/usr/bin/env python3
"""Writes OpenStreetMap XML for a made-up street map around the navigation fixtures
(tests/fixtures/nav_route.gpx, nav_ride.gpx, nav_loop.gpx), so the simulator's route page
screenshots show streets under the route. The routes themselves become streets, laid over a
street grid, with a river, a cycle path along it and a few parks.

Usage: nav_area_osm.py <fixtures-dir> <out.osm>; prints the bbox for the map writer."""
import math
import re
import sys

fixtures, out_path = sys.argv[1], sys.argv[2]

def track(name):
    s = open(f"{fixtures}/{name}").read()
    return [(float(a), float(b)) for a, b in re.findall(r'lat="([-\d.]+)" lon="([-\d.]+)"', s)]

route, ride, loop = track("nav_route.gpx"), track("nav_ride.gpx"), track("nav_loop.gpx")
pts = route + ride + loop
lat0, lat1 = min(p[0] for p in pts) - 0.01, max(p[0] for p in pts) + 0.01
lon0, lon1 = min(p[1] for p in pts) - 0.014, max(p[1] for p in pts) + 0.014
M_LAT = 111195.0
M_LON = M_LAT * math.cos(math.radians((lat0 + lat1) / 2))

nodes, ways = [], []
def node(lat, lon):
    nodes.append((len(nodes) + 1, lat, lon))
    return len(nodes)

def way(coords, tags, closed=False):
    ids = [node(a, b) for a, b in coords]
    if closed:
        ids.append(ids[0])
    ways.append((ids, tags))

def thin(coords, every):
    return coords[::every] + [coords[-1]]

# Streets every ~160 m, cut into blocks, a few blocks left out.
step_lat, step_lon = 160 / M_LAT, 160 / M_LON
names_ns = ["Alder", "Birch", "Cedar", "Dogwood", "Elm", "Fir", "Ginkgo", "Hazel", "Ivy", "Juniper", "Larch", "Maple",
            "Oak", "Pine", "Quince", "Rowan", "Spruce", "Tamarack", "Upas", "Willow"]
def river_lat(lon):
    x = (lon - lon0) * M_LON
    return lat0 + (lat1 - lat0) * 0.62 + (70 * math.sin(x / 700) + 30 * math.sin(x / 230)) / M_LAT

i = 0
lon = lon0
while lon <= lon1:
    major = i % 8 == 0
    name = f"{names_ns[i % len(names_ns)]} Ave" if i % 2 == 0 else ""
    lat = lat0
    while lat < lat1:
        a, b = lat, min(lat + step_lat, lat1)
        r = river_lat(lon)
        crosses = a < r + 40 / M_LAT and b > r - 40 / M_LAT
        if not (crosses and not major) and (major or (i * 7 + int(lat / step_lat)) % 13 != 0):
            way([(a, lon), (b, lon)], {"highway": "secondary" if major else "residential", "name": name})
        lat = b
    lon += step_lon
    i += 1
j = 0
lat = lat0
while lat <= lat1:
    major = j % 8 == 0
    name = f"{j + 1}th St" if j % 2 == 0 else ""
    lon = lon0
    while lon < lon1:
        a, b = lon, min(lon + step_lon, lon1)
        r = river_lat((a + b) / 2)
        if abs(lat - r) > 50 / M_LAT and (major or (j * 5 + int(lon / step_lon)) % 11 != 0):
            way([(lat, a), (lat, b)], {"highway": "tertiary" if major else "residential", "name": name})
        lon = b
    lat += step_lat
    j += 1

# The routes and the off-course ride are streets too.
way(thin(route, 4), {"highway": "residential", "name": "Route Rd"})
way(thin(ride, 4), {"highway": "residential", "name": "Detour Ln"})
way(thin(loop, 4), {"highway": "residential", "name": "Loop Rd"})

# River (a water area), with a cycle path on its south bank.
lons = [lon0 + (lon1 - lon0) * k / 200 for k in range(201)]
north = [(river_lat(x) + 28 / M_LAT, x) for x in lons]
south = [(river_lat(x) - 28 / M_LAT, x) for x in reversed(lons)]
way(north + south, {"natural": "water", "name": "Test River"}, closed=True)
way([(river_lat(x) - 40 / M_LAT, x) for x in lons], {"highway": "cycleway", "name": "River Path"})

# Parks: a few blocks near the routes.
for k, (plat, plon) in enumerate([route[len(route) // 5], route[len(route) // 2], loop[len(loop) // 3]]):
    dlat, dlon = 120 / M_LAT, 150 / M_LON
    way([(plat + 30 / M_LAT, plon + 30 / M_LON), (plat + 30 / M_LAT + dlat, plon + 30 / M_LON),
         (plat + 30 / M_LAT + dlat, plon + 30 / M_LON + dlon), (plat + 30 / M_LAT, plon + 30 / M_LON + dlon)],
        {"leisure": "park", "name": f"Park {k + 1}"}, closed=True)

stamp = 'version="1" timestamp="2026-12-15T00:00:00Z"'
with open(out_path, "w") as f:
    f.write('<?xml version="1.0" encoding="UTF-8"?>\n<osm version="0.6">\n')
    f.write(f'  <bounds minlat="{lat0:.7f}" minlon="{lon0:.7f}" maxlat="{lat1:.7f}" maxlon="{lon1:.7f}"/>\n')
    for nid, a, b in nodes:
        f.write(f'  <node id="{nid}" lat="{a:.7f}" lon="{b:.7f}" {stamp}/>\n')
    for k, (ids, tags) in enumerate(ways):
        f.write(f'  <way id="{len(nodes) + k + 1}" {stamp}>\n')
        f.write("".join(f'    <nd ref="{n}"/>\n' for n in ids))
        f.write("".join(f'    <tag k="{key}" v="{v}"/>\n' for key, v in tags.items() if v))
        f.write("  </way>\n")
    f.write("</osm>\n")
print(f"{lat0:.4f},{lon0:.4f},{lat1:.4f},{lon1:.4f}")
