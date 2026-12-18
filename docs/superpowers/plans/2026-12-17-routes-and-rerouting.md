# Routes and Rerouting Plan

**Goal:** get routes from Ride with GPS onto the unit without moving files by hand,
then add four ways of being guided that the unit can't do today:

1. **Go to start:** guide the rider from wherever they are to the start of a route.
2. **Back on route:** after leaving the route, guide the rider back onto it, ahead of where
   they left it.
3. **Route home:** on any ride, routed or not, guide the rider back to where the ride started.
4. **Import:** pick a route from a Ride with GPS account and have it on the unit.

**Decided (Jackson, 2026-12-17):** Ride with GPS only for now. Strava route import is set aside;
the Strava notes below stay for later.

This is a plan only. No code yet. Every step that changes a screen gets mockups and Jackson's
OK before it is built.

## Where things stand (main 4b6699b)

- **Routes:** GPX, TCX and FIT files in `routes/` on the eMMC (`core/nav/route_library`). They
  arrive from the phone page's Routes tab over Bluetooth (a file picked on the phone) or by
  USB drive. Settings > Routes and the ride menu's Routes open the same list, with "Stop
  navigation" while one is followed.
- **Following:** `RouteTracker` matches fixes to the route, raises off course (50 m for 5 s) and
  wrong way, and already knows the bearing to the nearest route point. Joining a route
  anywhere along it works (Phase 3 review focus 2). Turn cues come from the file or are
  computed from the line's shape (`cues.cpp`); the prompter beeps and the buzzer plays 0x02 /
  0x05.
- **Maps:** Mapsforge `.map` files under `computerhog/maps`, drawn by our own renderer. They are
  drawing data: ways are cut at tile edges, simplified per zoom level and carry no turn
  restrictions, so they can't be used as a road network for finding a way.
- **Network:** Wi-Fi on the unit with resumable HTTPS downloads (`https_fetch`), used for
  updates and planned for map downloads. The phone page signs in to Strava through Jackson's
  own Cloudflare Worker, today with the `activity:write` scope only.
- **Not kept today:** the line ridden so far. The recorder writes it to the FIT file but the
  engine keeps no copy to steer by.

## What the services allow (checked Dec 17, 2026)

**Ride with GPS.** Open API, no fee, no approval, commercial use allowed, no fixed rate limit
([terms](https://ridewithgps.com/api/v1/doc/terms.md)). Routes can be listed
(`GET /api/v1/routes.json`, paged) and downloaded as GPX, TCX or FIT
(`GET /api/v1/routes/{id}.{format}`). TCX and FIT include the route's cues as course points,
so we keep Ride with GPS's own turn instructions
([routes](https://ridewithgps.com/api/v1/doc/endpoints/routes.md)). Sign-in is OAuth with a
client secret (no PKCE), or for a personal tool an API key plus an auth token
([authentication](https://ridewithgps.com/api/v1/doc/authentication.md)).

**Strava (set aside for now).** Routes can be listed (`GET /athletes/{id}/routes`) and exported as GPX or TCX
(`GET /routes/{id}/export_gpx`, `export_tcx`). Private routes need the `read_all` scope, so
Jackson would sign in to Strava again once to grant it. Two things changed in 2026
([Strava's announcement](https://communityhub.strava.com/insider-journal-9/an-update-to-our-developer-program-13428),
[changelog](https://developers.strava.com/docs/changelog/)):

- Since June 1, 2026 a Standard tier API app (ours) needs a Strava subscription. Existing apps
  got three months free from June 30; a personal app made after that stops working without
  one ([forum report, Oct 2026](https://communityhub.strava.com/developers-api-7/subscription-requirement-for-personal-api-apps-a-step-backwards-for-strava-as-an-activity-hub-14048)).
  **This also applies to the ride uploads we already have.**
- On June 1, 2027 the base URL moves to `api-v3.strava.com` and tokens must go in headers.
  The relay should switch before then.

Strava's routes API has had no changes since 2024. Strava's TCX export carries no turn
instructions as far as we know, so Strava routes get computed cues, as today.

## Import: which path

| Path | Good | Bad |
|---|---|---|
| **A. Phone page** (Routes tab gets a Ride with GPS list, then sends over Bluetooth as now) | Reuses the relay and the Bluetooth transfer; nothing to type on the unit; keeps the route preview | Needs the phone and the Bluefy page open |
| **B. Unit over Wi-Fi** ("Sync routes" pulls a chosen collection) | No phone step at home; same download code as maps and updates | Sign-in on the unit is awkward (OAuth in a browser), so the phone page still does it once |
| **C. Relay only** (the Worker fetches routes and the unit or page asks it) | One place holding tokens | Keeps Jackson's Ride with GPS token in the Worker |

**Recommendation: A first, then B.**

- Phone page: the Routes tab gets "Ride with GPS" and "File" (today's picker). Ride with GPS
  sign-in is OAuth with a client secret, so the Worker does the one token exchange, as it does
  for Strava; the token then stays on the phone and route calls go straight to Ride with GPS
  (through the Worker only if Ride with GPS blocks browser calls, to be checked first). Routes
  download as TCX, which keeps Ride with GPS's cues. Pasting a route link
  (`ridewithgps.com/routes/123`) also works, for routes shared by friends.
- Unit: later, a "Sync routes" item that downloads every route in one chosen Ride with GPS
  collection over Wi-Fi with an auth token the phone page hands to the unit once. Plan a ride on
  the laptop, put it in the "ComputerHog" collection, and the unit has it next time it sees
  Wi-Fi.

## Finding a way on the unit: the options

All four guidance features need the same thing: a line from here to a target that follows real
roads. Where that line comes from is the main decision.

| Option | Works with no signal | Turn by turn on roads | Effort | Notes |
|---|---|---|---|---|
| **1. Straight arrow** (bearing and distance to the target) | Yes | No | Small | Already half there (`bearing_to_route_deg`). Fine near the target, poor across a river or a highway |
| **2. Backtrack** (follow the ridden line in reverse, loops cut out) | Yes | Yes, on roads you rode | Small to medium | Always rideable, uses the existing tracker and cues; long if the ride was a big loop |
| **3. Router on the unit** over a compact cycling road graph we build from OpenStreetMap for each region | Yes | Yes | Large | What Garmin, Wahoo and Karoo do. Needs a build tool, a file format, an A* search on the ESP32-S3 and a graph download per region |
| **4. Router on a server** (BRouter, GraphHopper or OSRM) called by the unit through the phone's hotspot, or by the phone page | No | Yes | Medium | Best routes for little code, but no signal means no reroute, hotspot drains the phone, and the iPhone page can't run in the background mid-ride |
| **5. Reuse BRouter's `.rd5` files** on the unit | Yes | Yes | Very large | Files exist for the whole world and BRouter is MIT, but the format is a compressed Java-specific encoding with a profile language. Porting it is bigger than our own format |

**Recommendation: build 1 and 2 first, then 3. Skip 4 and 5.**

Options 1 and 2 give a working "Route home" and "Go to start" within a couple of PRs, and they
stay as the fallback when no road graph covers the area. Option 3 is the real answer for back
on route and for going home on a different road. It fits the hardware:

- **Size (estimate):** Massachusetts has roughly half a million road junctions. With bike-relevant
  roads only, junction-to-junction edges, delta-coded shapes and street names, a graph file
  should land around 30 to 60 MB, next to the 192 MB map. The eMMC has 3.6 GB.
- **Speed (estimate, to measure):** A* with a straight-line estimate visits tens of thousands of
  junctions for a 10 km trip and a few hundred thousand for 50 km. With the graph in 1 km tiles
  read on demand into PSRAM, that is likely under a second for rejoining a route and a few
  seconds for a long way home. A spike in step 3a measures this on the unit before anything else
  is built on it.
- **Memory:** search state in PSRAM (about 16 bytes per junction visited), a few MB at most. Runs
  in its own task off the UI lock, like the map worker.
- **Data:** our own build tool (`tools/route_graph/`) reads a Geofabrik OSM extract and writes the
  graph. Same licence story as the maps: ODbL, "© OpenStreetMap contributors". Graph files would
  be published next to map files and downloaded the same way (Settings > Maps, one region =
  map + graph).
- **Bonus:** the graph knows street names, which gives street names in turn cues for computed
  routes too.

## How each feature behaves

**Go to start.** Choosing a route when the rider is more than 200 m from it asks "Go to start"
or "Join nearest" (the tracker already joins anywhere). Go to start builds a short lead-in course
to the route's first point and hands over to the route when the rider reaches it. Without a
graph: straight arrow with distance until within 200 m.

**Back on route.** Today the rider sees "Off course" and a pointer to the nearest point. New:
after off course has lasted a while (start with 15 s, or at once if the rider taps the banner),
the unit finds a way to a point on the route **ahead** of where they left it, never one already
ridden, picking among a few candidates 0.3 to 3 km ahead the one with the least extra distance.
The lead-in shows as a dashed line with its own cues; on rejoining, the main route takes over.
Without a graph: "Go back the way I came" (backtrack to where they left the route) plus the arrow.
Whether this happens on its own or after a "Reroute?" question is Jackson's call (mockups).

**Route home.** A new item in the ride menu (swipe down), for every ride. The ride's start point
is saved when the ride starts (first good fix) and kept with the ride so a restart doesn't lose
it. Choosing it offers "Fastest way home" (graph) and "Same way back" (backtrack). If a route was
being followed, it is paused, not lost: "Stop going home" returns to it. Without a graph, only
"Same way back" plus a straight arrow and distance home.

**Backtrack details.** The engine keeps the ridden line in PSRAM, one point per 10 m after
simplification (100 km is about 80 KB). Reversing it cuts out loops wherever the line passes
within 30 m of an earlier part of itself, so a lap of a park or a wrong turn isn't ridden again.
The result is a normal `Course`, so the tracker, cues, beeps and map line all work unchanged.

## Routes page on the unit

**Decided (Jackson, 2026-12-17):** mockups approved (project files `route-import/unit-routes-board.png`).
A Routes button on the home screen next to Ride and Settings (it leaves Settings). Choosing a route
there to start also starts the ride. The ride menu keeps Routes (switch or stop mid-ride) and gets
"Route home".

- **List:** the route being followed first, then nearest first; outline, distance, climbing, distance away.
- **Details:** preview with the rider's position and a dashed line to the start, distance, climbing,
  turns, climbing profile, Navigate and Delete.
- **Start options** (only when more than 200 m from the route): Go to start, Join nearest point,
  Just start. Go to start is a straight arrow and distance until the road graph exists.
- **Delete:** asks first, Keep selected by default; only removes the file from the unit.

## Phased plan

Each step is one PR with host tests and an independent review before merge.

0. **Routes page on the unit** as above, with Go to start as an arrow for now. No dependencies.

1. **Ride with GPS on the phone page.** Sign in (OAuth, token exchange in the Worker), route
   list with search, paste a link, preview, send as now. Phone page screenshots updated.
   *Mockups of the Routes tab first.* Strava route import comes later, if at all.
2. **Breadcrumb, start point and backtrack.** Keep the ridden line and start point, loop cutting,
   "Route home: Same way back", straight arrow and distance to a target. Host tests with the
   existing GPX fixtures. *Mockups of the ride menu item and the going-home banner first.*
3. **Road graph.**
   a. Spike: build a graph for a Boston area box, port nothing, time A* on the unit (cold and
      warm, 2 km / 10 km / 40 km). Go or no-go on option 3 from the numbers.
   b. `tools/route_graph/` builder and file format, host reader and A* in `core/route`, tests on a
      small fixture town.
   c. Graph files for Massachusetts published and downloaded with maps; USB copy works too.
4. **Go to start and Route home: fastest way**, using the graph, falling back to step 2 when no
   graph covers the area. *Mockups first.*
5. **Back on route.** Rejoin point selection, lead-in course, hand back to the main route,
   reroute again if the rider misses the lead-in. Auto or ask per Jackson's pick. *Mockups first.*
6. **Sync routes over Wi-Fi** from Ride with GPS (moved ahead on Dec 18 at Jackson's ask; mockups
   approved). The unit syncs the rider's pinned collection itself: a sync row atop Routes (and on
   opening Routes, unless turned off), New tags, a Ride with GPS page (hold the row). Sign-in comes
   from the phone page (its token, over the phone link as `rwgps.json`) or is typed once on the unit
   (relay `POST /rwgps/login` swaps email and password for a token). Pinned only; unpinned routes
   stay; a route deleted on the unit stays deleted until it changes upstream.

Steps 1 and 2 don't depend on each other and can run side by side. Steps 4 and 5 need 3.

## Open questions for Jackson

1. **Router:** OK to build our own graph and router on the unit (option 3), after the spike in
   step 3a? This is the biggest piece of work in the plan.
2. **Back on route:** reroute on its own after about 15 s off course, or ask first?
3. **Sync source:** is a Ride with GPS collection a good "send to unit" list, or would he rather
   pick routes one at a time on the phone?
