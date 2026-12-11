# ComputerHog Custom Hardware: Buildout Plan

## Context

ComputerHog is open-source bike computer software, currently running on a Geoid 700cc pro. The goal is our own hardware. Targets: **IPX7** (1 m of water for 30 min), **reliability/durability** (vibration, drops, heat, cold, UV), and **10+ hours of battery life**. Scope: ride data, GPS recording, Bluetooth sensors and breadcrumb route navigation on a **color display**. Quantity is a few units for personal use and friends.

Approach: build from **already-made components** (breakout boards wired together) wherever possible, with no custom main circuit board. Printing happens at BU EPIC and UpsideParts, so no personal 3D printer. The builder is very handy but has no formal engineering background, so the plan goes in stages that each teach one skill and end in something that works.

## Why a color memory-in-pixel (MIP) display

Two kinds of color screen fit a bike computer:

| | Bright color TFT (e.g. Newhaven NHD-2.8-CSXP-BREAKOUT, $29) | Color MIP (JDI LPM027M128C, 2.7", 400x240, 8 colors) |
|---|---|---|
| Sunlight | 1000 nits backlight, still washes out somewhat | Reflective: more readable the brighter the sun |
| Power | ~200 mA typical (datasheet), backlight always on | 30 µW at 1 update/s. Backlight 16 mA, only at night |
| Battery for 10 h | ~4,000-5,000 mAh (two 18650 cells, ~100 g) | 1200 mAh gives 40+ h |
| Ready to plug in | Yes | No: panel from AliExpress (often sold as a Wahoo replacement screen) plus one small adapter board |

**Choice: color MIP.** This is the display type Wahoo uses. The one custom part in the whole build is a small adapter board for it (connector, backlight switch, pin header), which Claude designs and JLCPCB assembles. The bright TFT stays as the fallback if panels can't be sourced.

## Parts list (per unit)

Everything is off the shelf except the display adapter.

| Block | Part | Price |
|---|---|---|
| Main board (BLE, LiPo charger, 2 MB flash, USB bootloader) | Adafruit Feather nRF52840 Express | $25 |
| GPS | SparkFun MAX-M10S breakout (Qwiic) + small u.FL patch antenna | $57 |
| Display | JDI LPM027M128C color MIP with backlight (AliExpress) | $35-60 (price varies) |
| Display adapter | Small board: FPC connector, backlight switch, pin header. JLCPCB assembles 5 at a time | ~$15 |
| Barometer (altitude, temperature) | Adafruit BMP390 | $11 |
| Battery gauge | Adafruit MAX17048 | $7 |
| Auto backlight | Adafruit VEML7700 light sensor | $5 |
| Battery | 1200 mAh LiPo with protection circuit (Adafruit) | $10 |
| Charging | 2-pin magnetic pogo connector + cable, wired to the Feather's USB power. Firmware updates and ride sync go over Bluetooth, so no data pins are needed | $8 |
| Buttons | 3 IP67 tact switches (C&K KSC) behind O-ring sealed plungers | $6 |
| Wiring | Silicone wire, soldered directly. No plug-in cables: they shake loose | $5 |
| Enclosure | SLS PA12 Black shell (UpsideParts, get a real quote) | $60-100 |
| Seals and hardware | O-ring cord, polycarbonate lens, VHB tape, ePTFE vent, heat-set inserts, screws, mount tab | $20 |
| Conformal coating | Share of a can of MG Chemicals 422B | $3 |
| **Per unit** | | **~$260-340** |

This is more per unit than a custom circuit board would be (~$150-220), because breakout boards cost more than bare chips. That premium buys skipping the circuit board design, which was the longest and riskiest phase.

## Other design decisions

| Block | Choice | Why |
|---|---|---|
| Enclosure material | SLS PA12 Black for real units | Tough, heat and UV tolerant. Avoid PLA, standard resin and carbon-filled plastics (they block GPS) |
| Sealing | Silicone O-ring cord in a groove, stainless screws into brass heat-set inserts, lens bonded with 3M VHB, adhesive ePTFE vent | Each opening has a defined seal (see `hardware/enclosure/`) |
| Lens | 1 mm polycarbonate, ordered cut (SendCutSend / Ponoko) | Impact resistant |
| Mount | Bought quarter-turn tab screwed/bonded to the back, compatible with common out-front mounts | Stronger than a printed tab |
| Firmware | PlatformIO + Arduino (Adafruit nRF52 core), in this repo | Easiest path for a non-engineer |
| CAD (free) | CadQuery for the enclosure (written as code with Claude), KiCad for the adapter board | All free |

## Power budget (why 10 h is safe)

| Load | Average current |
|---|---|
| Feather nRF52840 + BLE to 3 sensors (incl. the board's own idle draw) | ~3 mA |
| GPS tracking at 1 Hz | ~9 mA |
| Color MIP display, 1 update/s | ~0.01 mA |
| Barometer, gauge, light sensor | ~0.3 mA |
| **Daytime total** | **~12-13 mA** |
| Backlight at night (auto-dimmed) | +5-16 mA |

1200 mAh / 13 mA = ~90 h on paper. Halve it for cold, battery aging and imperfect firmware and it is still ~45 h. With the backlight on all night it is still ~20 h. The real risk is firmware that never sleeps, which is why a power profiler is on the tool list and power is measured at every stage.

## Phases, exit criteria and timeline

Assumes ~8-10 hours/week.

| Phase | Weeks | Work | Exit criteria |
|---|---|---|---|
| 0. Setup + skills | 1-3 | Buy tools. Through-hole soldering practice kit. Multimeter basics, LiPo safety. Order 2 display panels right away (AliExpress shipping is slow) | Clean solder joints; can measure voltage and current safely |
| 1. Display adapter | 1-6 | Claude designs the adapter in KiCad; you review it and order assembled boards from JLCPCB; test it with the panel | Panel shows a color test pattern driven by the Feather |
| 2. Breadboard electronics | 2-8 | Feather + GPS + sensors + battery on a breadboard. Firmware: speed, time, heart rate over BLE, record a ride to flash, sync to phone | Live data on the screen; under 15 mA on the power profiler |
| 3. Seal test | 4-10 | Gasket test box: fit print on EPIC FDM, seal iterations on EPIC Formlabs resin, then 1-2 in SLS PA12 | SLS box passes 1 m / 30 min with a dry paper towel inside, 3 times |
| 4. Ride prototype | 8-14 | Soldered build in an EPIC-printed case (not sealed). Breadcrumb navigation. Ride it | 5 rides with no crash or reset; full battery rundown gives 25 h or more |
| 5. Enclosure v1 | 12-20 | Shell shaped around the measured real parts, with a printed internal tray that holds the boards | Everything fits; passes the IPX7 test |
| 6. Final enclosure + validation | 20-30 | Fix what v1 showed. Full test list below, plus 500+ km of real riding | All tests pass on 2 units |
| 7. Build units | 28-32 | Build 3-5 units, conformal coat, document assembly | Units in riders' hands |

**Total: about 7-8 months part-time.** EPIC gives personal projects the lowest priority, so expect slower print queues near the end of semesters.

## Using BU EPIC

EPIC (from its public pages, checked Dec 2026) has Bambu Lab FDM printers (the H2D runs ASA and PA), Formlabs Form 3/Form 4 resin printers, 3 CO2 laser cutters, 2 waterjets, CNC mills and lathes, metrology and injection molding. Its rules shape where each job happens:

| Job | Where | Why |
|---|---|---|
| Enclosure fit prints, ride prototype case, internal trays | EPIC FDM (ASA or PA on the H2D, PETG on the others) | Free or cheap, fast turns |
| Gasket/button/lens seal iterations | EPIC Formlabs (Tough 2000 or Rigid resin) | Resin parts are not porous and hold accurate bores and sealing faces, so they can pass a real water test. Not for final parts: resin goes brittle in sunlight |
| Final shells | SLS PA12 at UpsideParts | EPIC lists no SLS/MJF printer |
| Prototype lenses | EPIC laser, cast acrylic | Allowed material. Fine for test boxes |
| Final lenses | Ordered polycarbonate (SendCutSend/Ponoko) | **Polycarbonate is banned on EPIC lasers.** Acrylic cracks on impact, so it is not for real units |
| Mount tab, metal brackets (optional) | EPIC waterjet / CNC in aluminum | Stronger than plastic |
| All electronics, soldering, battery work | Home bench | **EPIC forbids LiPo batteries.** It lists no electronics bench either |

Before relying on it, confirm with EPIC staff:
1. Who pays for filament and resin (the pages don't say). You may supply your own resin.
2. That carrying your own parts home is fine. The rules ban "shipping parts off campus" and "production of multiple items for sale". Building a few units for friends is not for sale, but ask.
3. Whether gasket silicone and VHB tape can be laser cut there.
4. Whether another BU space (e.g. BUild Lab or an ECE lab) has soldering stations you could use instead of buying your own.

## Tools to buy (home bench only)

EPIC covers printing, laser cutting and metrology. Because the build uses ready-made boards and JLCPCB places the tiny parts on the adapter, there is no fine surface-mount soldering. So the hot air station, microscope, bench power supply (the PPK2 doubles as an adjustable supply) and debugger (the Feather programs over USB) are no longer needed.

| Item | Example | Cost |
|---|---|---|
| Soldering iron + stand + tips (also presses heat-set inserts) | Pinecil v2 kit | $40-60 |
| Heat-set insert tips | for the iron | $20 |
| Multimeter | Auto-ranging | $40-60 |
| Power profiler + adjustable supply | Nordic PPK2 (key for battery life) | $100 |
| Logic analyzer | 8-channel USB clone, for display debugging | $15 |
| Hand tools + consumables | Solder, flux, wick, strippers, flush cutters, tweezers, silicone wire, heat shrink, breadboard, jumpers, helping hands | $70-100 |
| Digital calipers | for measuring parts to design the enclosure around | $25 |
| LiPo safety | Fire-safe charging bag + small ABC extinguisher | $40 |
| Water test rig | 1.2 m capped PVC tube or a deep bucket + weights | $30-60 |
| **Tools total** | | **~$380-480** |

## Cost summary

| One-time development | Cost |
|---|---|
| Tools | $380-480 |
| Prototype electronics set (Feather, GPS, 2 display panels in case one is bad, sensors, battery, breadboard) | $230-280 |
| Display adapter boards, 2 runs of 5 assembled boards | $120-200 |
| Enclosure development (EPIC material, 2 SLS test boxes, 2 SLS enclosure revisions, test lenses and seal supplies) | $350-500 |
| Testing and misc | $100 |
| Contingency (20%) | $240-310 |
| **Development total** | **~$1,420-1,870** |
| **Per finished unit** | **~$260-340** |
| **Project total with 3 units** | **~$2,200-2,900** |
| **Project total with 5 units** | **~$2,720-3,570** |
| Add if not already owned: BLE heart rate strap + speed/cadence sensor | ~$90 |

All prices are estimates from Dec 2026 listings. The display panel price is the least certain.

## Reliability and durability details

- **Vibration:** every connection soldered, no plug-in cables. Silicone or hot glue strain relief on every joint. Boards screwed to a printed internal tray; battery held with a foam pad and VHB.
- **Wet charging pins:** pins exposed to water with voltage on them corrode fast. The pogo pins carry charge power only, and the Feather's input diode keeps battery voltage off them when unplugged. A TVS diode across them handles static.
- **Cold:** the Feather's charger has no temperature sensor, so charge indoors and never below 0 C. Firmware warns using the barometer's temperature reading. Battery is sized for -30% capacity in cold.
- **Heat:** a black case in sun can pass 60 C. PA12 handles it.
- **Second line of defense:** conformal coat all boards (except the display face and connectors), so a small leak does not kill the unit.
- **GPS antenna:** facing up at the top of the case, away from the battery and screws.
- **Drop/impact:** recessed lens edge, rounded corners, thick walls.

## Risks

- **Display panel sourcing:** AliExpress price, genuineness and backlight cable variants. Mitigation: buy 2 early and test before designing the final enclosure around them. Fallback: the Newhaven bright TFT with a 2x 18650 battery.
- **Display adapter:** the one custom part. Mitigation: it is small and simple, JLCPCB assembles it, Claude designs it and you review it.

## Validation tests (pass on 2 units)

1. **IPX7:** 1 m depth for 30 min (IEC 60529 procedure), dry paper towel inside, 3 cycles, plus once right after thermal cycling.
2. **Battery:** full rundown with GPS + 3 sensors at room temp (target 25 h+) and in a freezer at about -5 C (target 10 h+).
3. **Thermal cycling:** 5 cycles freezer to hot car / 60 C oven (low and careful, battery removed for oven) then re-run IPX7.
4. **Drop:** 1.2 m onto concrete, 6 faces, then IPX7.
5. **Vibration:** 500 km on rough roads/gravel plus zip-tied to a rack on a car trip.
6. **UV:** 3 months outdoors, check for cracking or brittleness.
7. **Rain:** ride in rain, check buttons still work and screen does not fog (vent working).
8. **Software:** 20 recorded rides with zero corrupted files.

## Regulatory note

The Feather's radio is a pre-certified module. Building fewer than 5 units for personal use (not for sale) falls under FCC hobby rules (Part 15.23) in the US. If this ever becomes a product, FCC/CE testing and injection molding would be a separate plan.

## Where Claude helps

Firmware (all of it, in this repo), the display adapter board design, CadQuery enclosure scripts with STEP/STL exports, wiring diagrams, BOM building, power budget math, test procedures and troubleshooting. You do the purchasing, soldering, printing, assembly and testing.

## Repo layout

- `docs/hardware-plan.md`: this plan, kept as a living document
- `hardware/enclosure/`: CadQuery scripts + exported STEP/STL (first: `gasket_test_box.py`)
- `hardware/display-adapter/`: KiCad project for the display adapter (Phase 1)
- `hardware/bom/`: parts lists with links and prices
- `firmware/`: PlatformIO project (Phase 2)

## Status

- [x] Plan written
- [x] Gasket test box CAD (`hardware/enclosure/`), ready to print
- [ ] Phase 0: tools and skills, order display panels
