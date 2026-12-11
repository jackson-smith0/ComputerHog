# ComputerHog Custom Hardware: From-Scratch Buildout Plan

## Context

ComputerHog is open-source bike computer software, currently running on a Geoid 700cc pro. The goal is our own hardware. Targets: **IPX7** (1 m of water for 30 min), **reliability/durability** (vibration, drops, heat, cold, UV), and **10+ hours of battery life**. Scope chosen: ride data, GPS recording, Bluetooth sensors and breadcrumb route navigation. Quantity is a few units for personal use and friends. No tools are owned yet. The builder is very handy but has no formal engineering background, so the plan goes in stages that each teach one skill and end in something that works.

## Key design decisions (recommended, one option each)

| Block | Choice | Why |
|---|---|---|
| Processor + Bluetooth | Nordic **nRF52840**: Adafruit Feather for prototypes, then a pre-certified module (Raytac MDBT50Q) on our own board | Very low power, mature BLE for HR/power/cadence sensors. A pre-certified module means no RF design work |
| GPS | **u-blox MAX-M10S** + 25x25 mm patch antenna | About 25 mW while tracking, multi-constellation, breakout boards available |
| Display | **Sharp Memory LCD 2.7" 400x240** (LS027B7DH01) | Readable in direct sun, draws microwatts. Tradeoff: monochrome, no backlight in v1 (riders use a bar light at night; edge-lit lens is a v2 option) |
| Altitude | Bosch **BMP390** barometer | Accurate climbing data, tiny power |
| Storage | 16 MB QSPI flash (W25Q128) on the board | No SD card slot to seal or shake loose. 10 h ride is about 1 MB |
| Battery | **1000 mAh LiPo** with protection circuit and thermistor (e.g. 503450 size) | Big margin, see power budget |
| Power chips | TI BQ25180 charger (with cold-charge cutoff), MAX17048 fuel gauge, TPS62840 3.3 V regulator | Safe charging, accurate battery %, almost zero standby drain |
| Charging/data | **4-pin magnetic pogo connector**, gold plated, potted in epoxy | Fully sealable. No rubber flap to wear out |
| Buttons | Printed plunger sealed with an O-ring in a bore, pressing an IP67 tact switch (C&K KSC) inside | Two layers of water protection, the approach watches use |
| Enclosure | Home FDM (ASA) for fit checks, **SLS PA12 Black from UpsideParts** for real units | PA12 is tough and heat/UV tolerant. Avoid PLA, standard resin and carbon-filled plastics (they block GPS) |
| Sealing | Silicone O-ring cord in a groove + stainless screws into brass heat-set inserts; lens bonded with 3M VHB; adhesive ePTFE vent | Each opening has a defined seal |
| Lens | 1 mm polycarbonate, laser cut (SendCutSend / Ponoko) | Impact resistant, cheap |
| Mount | Bonded/screwed quarter-turn tab compatible with common out-front mounts | Uses mounts people already own; a bought tab is stronger than a printed one |
| Firmware | PlatformIO + Arduino (Adafruit nRF52 core), in this repo | Easiest path for a non-engineer; can move to Zephyr later |
| CAD/EDA (free) | KiCad (PCB), CadQuery (enclosure, written as code with Claude's help), Onshape free or Fusion personal for visual checks | All free |

### Power budget (why 10 h is safe)

| Load | Average current |
|---|---|
| nRF52840 running + BLE to 3 sensors | ~2 mA |
| GPS tracking at 1 Hz | ~9 mA |
| Memory LCD updating 1x/s | ~0.05 mA |
| Barometer, flash writes, fuel gauge | ~0.2 mA |
| Regulator and leakage | ~0.1 mA |
| **Total** | **~11-12 mA** |

1000 mAh / 12 mA = ~80 h on paper. Cut that in half for cold weather, battery aging and imperfect firmware and it is still ~40 h. The real risk to battery life is firmware that never sleeps, which is why a power profiler is on the tool list and power is measured at every stage.

## Phases, exit criteria and timeline

Assumes ~8-10 hours/week. Full-time would roughly halve it.

| Phase | Weeks | Work | Exit criteria |
|---|---|---|---|
| 0. Setup + skills | 1-4 | Buy tools. Solder 2 practice kits (one through-hole, one SMD). Learn multimeter basics, KiCad intro (Phil's Lab / Contextual Electronics videos), LiPo safety | Clean SMD solder joints; can measure voltage/current safely |
| 1. Breadboard prototype | 3-10 | Wire Feather + GPS + display + barometer + fuel gauge on breadboard. Firmware: show speed/time/HR, record a track to flash, export to phone over BLE | Desk unit shows live GPS speed and HR. Measured current under 15 mA on the power profiler |
| 2. Ride prototype | 10-16 | Move to soldered protoboard in a home-printed ASA case (not sealed). Add breadcrumb route display. Ride it | 5 rides recorded with no crash or reset; full battery rundown test gives 25 h or more |
| 3. Enclosure seal test | 8-12 (parallel) | Claude writes a CadQuery gasket test box (same groove, screws, vent, button plunger, lens). Fit check on EPIC FDM, seal iterations on EPIC Formlabs resin, then order 1-2 in SLS PA12 | SLS test box passes 1 m / 30 min with a dry paper towel inside, 3 times |
| 4. Custom PCB v1 | 14-26 | Schematic + layout in KiCad around the module. Get a review (r/PrintedCircuitBoard free, or a paid freelance review $200-400). Order 5 assembled boards from JLCPCB/PCBWay; you solder only battery and pogo connector | Board powers up, every chip talks, firmware runs, current matches breadboard |
| 5. Enclosure v1 | 20-30 | Shell shaped around the frozen board outline. Fit prints at EPIC (FDM/resin), then SLS. Seal the inside of SLS parts with a thin coating | Board, battery, display, buttons fit; passes the IPX7 test |
| 6. PCB v2 + final enclosure | 26-36 | Fix v1 board mistakes (expect some). Final enclosure revision | Everything in one unit, passes all tests below |
| 7. Validation | 34-42 | Full test list below, plus 500+ km of real riding | All tests pass on 2 units |
| 8. Build units | 42-46 | Build 3-5 units, conformal coat boards, document assembly | Units in riders' hands |

**Total: about 10-11 months part-time.** EPIC removes the wait for a printer of your own and makes enclosure turns faster. But personal projects get the lowest priority there, so expect slower queues near the end of semesters.

## Using BU EPIC

EPIC (from its public pages, checked Dec 2026) has Bambu Lab FDM printers (the H2D runs ASA and PA), Formlabs Form 3/Form 4 resin printers, 3 CO2 laser cutters, 2 waterjets, CNC mills and lathes, metrology and injection molding. Its rules shape where each job happens:

| Job | Where | Why |
|---|---|---|
| Enclosure fit prints | EPIC FDM (ASA or PA on the H2D, PETG on the others) | Free or cheap, fast turns |
| Gasket/button/lens seal iterations | EPIC Formlabs (Tough 2000 or Rigid resin) | Resin parts are not porous and hold accurate bores and sealing faces, so they can pass a real water test. Not for final parts: resin goes brittle in sunlight |
| Final shells | SLS PA12 at UpsideParts | EPIC lists no SLS/MJF printer |
| Prototype lenses | EPIC laser, cast acrylic | Allowed material. Fine for test boxes |
| Final lenses | Ordered polycarbonate (SendCutSend/Ponoko) | **Polycarbonate is banned on EPIC lasers.** Acrylic cracks on impact, so it is not for real units |
| Mount tab, metal brackets (optional) | EPIC waterjet / CNC in aluminum | Stronger than plastic |
| All electronics, soldering, battery work | Home bench | **EPIC forbids LiPo batteries.** It lists no electronics bench either |
| Future higher volume | EPIC injection molding | Only worth it past ~50 units |

Before relying on it, confirm with EPIC staff:
1. Who pays for filament and resin (the pages don't say). You may supply your own resin.
2. That carrying your own parts home is fine. The rules ban "shipping parts off campus" and "production of multiple items for sale". Building a few units for friends is not for sale, but ask.
3. Whether gasket silicone and VHB tape can be laser cut there.
4. Whether another BU space (e.g. BUild Lab or an ECE lab) has an electronics bench with hot air rework and an oscilloscope.

## Tools to buy (home electronics bench)

EPIC covers 3D printing, laser cutting and calipers/metrology, so those are gone from the list. Everything here is for electronics and battery work, which has to happen at home.

| Item | Example | Cost |
|---|---|---|
| Soldering iron + stand + tips | Pinecil v2 kit, or Hakko FX-888D | $40-110 |
| Hot air rework station | 858D-class | $60-100 |
| Multimeter | Auto-ranging, true RMS | $40-60 |
| Bench power supply | 30 V / 5 A adjustable with current limit | $60-100 |
| Power profiler | Nordic PPK2 (key for battery life) | $100 |
| SWD debugger | SEGGER J-Link EDU Mini (non-commercial use) | $60 |
| Logic analyzer | 8-channel USB clone | $15 |
| USB microscope / magnifier | for inspecting SMD joints | $40 |
| Hand tools + consumables | Tweezers, flux, solder, wick, IPA, strippers, flush cutters, silicone wire, heat shrink, breadboards, jumpers, ESD mat | $100-150 |
| Digital calipers | Handy at home for checking parts | $25 |
| Heat-set insert tips | for the soldering iron | $20 |
| LiPo safety | Fire-safe charging bag + small ABC extinguisher | $40 |
| Water test rig | 1.2 m capped PVC tube or a deep bucket + weights; optional vacuum chamber + pump for fast leak checks | $30-90 |
| **Tools total** | | **~$630-910** (was $1,300-1,700 before EPIC) |

## Materials and parts

**Phase 1-2 dev parts (2 sets): ~$350-450**
Feather nRF52840 Express x2 ($50), SparkFun MAX-M10S breakout x2 + patch antennas ($120), Adafruit Sharp 2.7" display breakout x2 ($90), BMP390 x2 ($22), MAX17048 x2 ($14), SPI flash breakout ($10), 1000 mAh LiPos x3 ($35), buttons/protoboard/wire ($30). Add a BLE heart rate strap and speed/cadence sensor (~$90) if not already owned.

**PCB, two spins: ~$700-1,000**
5 assembled boards per spin incl. parts, setup fees and shipping (~$250-400 per spin), plus modules, displays, antennas, batteries and pogo connectors for ~6 units.

**Enclosure: ~$550-850**
EPIC filament/resin (budget $50 in case you pay for material), SLS test boxes + 2-3 enclosure revisions + final shells (~$50-120 per two-piece set; get real quotes at quote.upsideparts.com), silicone O-ring cord kit ($20), acrylic for test lenses ($15), polycarbonate final lenses ordered cut ($40), 3M VHB 5925 ($20), adhesive ePTFE vents ($30), brass inserts + stainless screws ($20), interior sealing coating ($30), mount tabs ($20), conformal coating MG Chemicals 422B ($25).

**Testing and misc: ~$100.** Contingency 20%.

### Cost summary

| Bucket | Cost |
|---|---|
| Tools | $630-910 |
| Dev parts | $350-450 |
| PCB spins | $700-1,000 |
| Enclosure | $550-850 |
| Testing/misc | $100 |
| Contingency (20%) | $470-660 |
| **Total project** | **~$2,800-3,970** (was $3,650-4,950 before EPIC) |
| **Per finished unit after development** | **~$150-220** (module $12, GPS $18, antenna $8, display $35, other chips $15, board $15, battery $10, SLS shell $60, seals/lens/vent/screws $15, pogo + cable $14, mount $3) |

## Reliability and durability details

- **Wet charging pins:** pins exposed to water with voltage on them corrode fast. Pins are charge-input only, behind a diode, so battery voltage never sits on them. TVS diodes on every pin for static.
- **Cold:** charger blocks charging below 0 C (thermistor). Size battery for -30% capacity in cold.
- **Heat:** black case in sun can pass 60 C. PA12 handles it; charger stops above 45 C.
- **Vibration:** no loose connectors. Battery soldered or locking connector, held with foam pad and VHB. Heavy parts glued.
- **Second line of defense:** conformal coat the board, so a small leak does not kill it.
- **GPS antenna:** facing up at the top of the case, away from the battery and screws.
- **Drop/impact:** recessed lens edge, rounded corners, 2.5 mm walls.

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

Pre-certified radio modules plus building fewer than 5 units for personal use (not for sale) falls under FCC hobby rules (Part 15.23) in the US. If this ever becomes a product, FCC/CE testing and injection molding would be a separate plan.

## Where Claude helps

Firmware (all of it, in this repo), CadQuery enclosure scripts with STEP/STL exports, schematic and layout review checklists, BOM building, power budget math, test procedures and troubleshooting during bring-up. You do the purchasing, soldering, printing, assembly and testing.

## Repo layout

- `docs/hardware-plan.md`: this plan, kept as a living document
- `hardware/enclosure/`: CadQuery scripts + exported STEP/STL (first: `gasket_test_box.py`)
- `hardware/pcb/`: KiCad project (Phase 4)
- `hardware/bom/`: parts lists with links and prices
- `firmware/`: PlatformIO project (Phase 1)

## Status

- [x] Plan written
- [x] Gasket test box CAD (`hardware/enclosure/`), ready to print
- [ ] Phase 0: tools and skills
