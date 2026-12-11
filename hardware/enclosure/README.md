# Enclosure

## Gasket test box

`gasket_test_box.py` builds a small sealed box with the same sealing features planned for the real bike computer. It lets us prove the seals hold water before any electronics go inside. It is Phase 3 of [the hardware plan](../../docs/hardware-plan.md).

| File | What it is |
|---|---|
| `exports/gasket_test_base.step / .stl` | Box base, 86 x 64 x 20 mm, with seal groove, insert holes, button bore and vent hole |
| `exports/gasket_test_lid.step / .stl` | Lid, 5 mm thick, with display window and lens pocket |
| `exports/gasket_test_plunger.step / .stl` | Side button plunger with an O-ring groove |

STEP files are for print services (UpsideParts asks for STEP when precision matters). STL files are for your own printer.

### Regenerating

```bash
pip install cadquery
```

```bash
python gasket_test_box.py
```

All sizes are in the parameter block at the top of the script. The script refuses to export if a change makes a wall too thin.

### What to print

1. **Fit check: FDM at BU EPIC** in ASA or PA (H2D) or PETG. Use 4+ walls, and 100% infill for the plunger. FDM layer lines leak, so this print is for fit only.
2. **Seal iterations: Formlabs resin at EPIC** (Tough 2000 or Rigid). Resin parts are not porous and come out accurate, so a seal failure here points at the design, not the material. Change the design and reprint here until it passes. Resin goes brittle in sunlight, so it is not for real units.
3. **Final check: SLS PA12 Black from UpsideParts.** Order 2 sets (base + lid + 2 plungers) once the resin box passes. This confirms the real material seals too.

### Parts to buy for each box

| Part | Spec |
|---|---|
| Silicone O-ring cord | 2.0 mm diameter, 70A hardness. About 240 mm per box |
| Cyanoacrylate (super glue) | To join the cord ends into a ring |
| Heat-set inserts | M2.5, 4 mm long, x4. Check the hole size in the insert datasheet against `INSERT_HOLE_D` (3.6 mm) |
| Screws | M2.5 x 8 mm stainless socket head, x4 |
| Button O-ring | 2.5 mm ID x 1.0 mm cross section, nitrile or silicone, x1 |
| Lens | Test boxes: 1.0 mm cast acrylic, laser cut at EPIC, 65.7 x 43.7 mm with 3 mm corner radius. Real units: 1.0 mm polycarbonate, ordered cut (polycarbonate is banned on EPIC lasers) |
| Lens tape | 3M VHB 5925 (0.64 mm), cut into a frame 3 mm wide |
| Vent | Adhesive ePTFE vent sticker, 8-10 mm |
| 4.2 mm drill bit | To ream the button bore after printing |
| Silicone grease | A small dab on the button O-ring |

### Assembly

1. Drill the button bore through with the 4.2 mm bit by hand. Printed holes come out undersized and rough, and the O-ring needs a smooth, exact bore. Resin prints may already be close: try the plunger first and ream only if needed.
2. Press the heat-set inserts in with the soldering iron (about 220 C for PA12). Keep them straight and flush with the top.
3. Cut the O-ring cord to length so it sits in the groove without stretching. Glue the ends with a tiny drop of super glue, let it cure, and lay it in the groove.
4. Stick the VHB frame in the lens pocket, then press the lens in firmly for 30 seconds. VHB reaches full strength after 24 hours: wait before water testing.
5. Grease the button O-ring lightly, roll it into the plunger groove, and push the plunger out through the bore from the inside.
6. Stick the vent over the vent hole on the inside wall. Press it hard all around the edge.
7. Put a folded dry paper towel inside. Fit the lid and tighten the 4 screws a little at a time in an X pattern until the lid touches the base all around. Do not overtighten: the lid touching the rim sets the gasket squeeze.

### Water test (IPX7 style)

1. Weigh the box (kitchen scale).
2. Sink it so the top is at least 1 m below the surface (1.2 m capped PVC tube, or the deep end of a pool) for 30 minutes. Weigh it down; it floats.
3. Pull it out, dry the outside fully, weigh again, open it and check the paper towel.
4. **Pass:** towel completely dry, no water droplets inside. Weight gain only from water on the outside.
5. Repeat 3 times. Then press the button 200 times and test again.

If it fails, look for the wet spot on the towel. It usually points straight at the leak: seam, lens, button or vent. Note what failed before changing the design.

### Design numbers

- Gasket squeeze: 2.0 mm cord in a 1.5 mm deep groove = 25% compression, 81% groove fill.
- Button O-ring squeeze: 20% radial.
- Screws are outside the gasket line, so their holes never connect to the inside.
- Lens pocket depth 1.7 mm = 1.0 mm lens + 0.64 mm VHB, so the lens sits just below the surface and is protected from scratches.
- Window 60 x 37 mm is sized for a 2.7" 400x240 panel (about 58.8 x 35.3 mm active area), which fits the planned JDI LPM027M128C color display. Confirm the active area against the panel's datasheet when it arrives and adjust `WINDOW_L` / `WINDOW_W` if needed.

Not in this test box yet: the charging pogo connector. It gets added once the exact connector is chosen.
