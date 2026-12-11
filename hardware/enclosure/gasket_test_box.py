"""
Gasket test box for the ComputerHog enclosure.

A small sealed box that copies the sealing features planned for the real
bike computer, so they can be water tested cheaply before the electronics
exist:

  * O-ring cord face seal in a groove on the base rim
  * 4 corner screws (M2.5 into brass heat-set inserts), outside the seal
  * Recessed pocket in the lid for a bonded 1 mm polycarbonate lens
  * Side button: printed plunger sealed by an O-ring in a bore
  * Vent hole with a flat pad inside for an adhesive ePTFE vent

Run:   python gasket_test_box.py
Output: exports/gasket_test_base.{step,stl}
        exports/gasket_test_lid.{step,stl}
        exports/gasket_test_plunger.{step,stl}

All sizes are in millimetres and live in the parameter block below, so a
change is one edit and a re-run.
"""

from math import sqrt
from pathlib import Path

import cadquery as cq

# ---------------------------------------------------------------- parameters
# Overall box
OUTER_L = 86.0          # outside length (X)
OUTER_W = 64.0          # outside width (Y)
OUTER_R = 8.0           # outside corner radius (plan view)
BASE_H = 20.0           # base height, floor to sealing face
FLOOR_T = 2.5           # floor thickness
LID_T = 5.0             # lid thickness

# Cavity: rectangle with chamfered corners, leaving solid corners for screws
CAV_L = 74.0
CAV_W = 52.0
CAV_CHAMFER = 12.0

# Face seal. 2.0 mm silicone cord in a 2.6 x 1.5 groove:
#   compression = (2.0 - 1.5) / 2.0 = 25 %
#   groove fill = pi * 1.0^2 / (2.6 * 1.5) = 81 %  (keep under ~90 %)
CORD_D = 2.0
GROOVE_W = 2.6
GROOVE_D = 1.5
GROOVE_GAP = 1.7        # wall between cavity and inner edge of groove

# Screws: M2.5 socket head into heat-set inserts in the base
SCREW_X = 37.0          # screw centre, +/- X
SCREW_Y = 26.0          # screw centre, +/- Y
INSERT_HOLE_D = 3.6     # check against your insert's datasheet
INSERT_HOLE_DEPTH = 6.5
SCREW_CLEAR_D = 2.9     # through hole in lid
SCREW_HEAD_D = 5.0      # counterbore for M2.5 socket head (4.5 mm head)
SCREW_HEAD_DEPTH = 2.6

# Lens. Window sized for a 2.7" 400x240 panel (about 58.8 x 35.3 active),
# planned: JDI LPM027M128C color MIP. Confirm against its datasheet.
WINDOW_L = 60.0         # see-through opening
WINDOW_W = 37.0
LENS_L = 66.0           # lens pocket (lens cut ~0.3 mm smaller)
LENS_W = 44.0
LENS_POCKET_D = 1.7     # 1.0 mm lens + 0.64 mm VHB 5925
WINDOW_R = 1.5
LENS_R = 3.0

# Side button: plunger with O-ring, pushes an IP67 tact switch inside
BTN_Z = 10.0            # height of bore centre above the floor bottom
BTN_X = 0.0             # position along the long side
BORE_D = 4.2            # drill/ream to exactly this after printing
SHAFT_D = 4.0
ORING_CS = 1.0          # O-ring cross section (e.g. 2.5 ID x 1.0)
ORING_GROOVE_D = 2.6    # radial squeeze: (2.6 + 2*1.0 - 4.2)/2 / 1.0 = 20 %
ORING_GROOVE_W = 1.3
FLANGE_D = 8.0          # inside stop so the plunger cannot fall out
FLANGE_T = 1.2
PROTRUDE = 1.0          # how far the plunger sticks out past the wall
NUB_D = 2.0             # pushes the switch
NUB_L = 1.5

# Vent: small hole, flat pad inside for an adhesive ePTFE vent sticker
VENT_HOLE_D = 2.0
VENT_Z = 10.0

EXPORT_DIR = Path(__file__).parent / "exports"

# ------------------------------------------------------------------- derived
WALL_SIDE = (OUTER_W - CAV_W) / 2       # thickness of the long walls
GROOVE_IN = GROOVE_GAP                  # groove offsets from cavity outline
GROOVE_OUT = GROOVE_GAP + GROOVE_W


def check_geometry():
    """Fail loudly if a parameter change breaks a minimum wall."""
    wall_end = (OUTER_L - CAV_L) / 2
    outer_margin = min(WALL_SIDE, wall_end) - GROOVE_OUT
    assert outer_margin >= 1.2, f"wall outside groove too thin: {outer_margin:.2f}"

    # Screw hole to groove: distance from screw centre to the groove's
    # outer edge along the chamfer (line x + y = k).
    k = (CAV_L / 2 - CAV_CHAMFER) + CAV_W / 2
    k_groove_outer = k + GROOVE_OUT * sqrt(2)
    d = (SCREW_X + SCREW_Y - k_groove_outer) / sqrt(2) - INSERT_HOLE_D / 2
    assert d >= 1.5, f"screw insert too close to groove: {d:.2f}"

    # Screw hole to outside corner
    cx, cy = OUTER_L / 2 - OUTER_R, OUTER_W / 2 - OUTER_R
    d_corner = OUTER_R - sqrt((SCREW_X - cx) ** 2 + (SCREW_Y - cy) ** 2)
    d_edge = min(OUTER_L / 2 - SCREW_X, OUTER_W / 2 - SCREW_Y, d_corner)
    assert d_edge - INSERT_HOLE_D / 2 >= 1.5, "screw insert too close to outside"

    assert LID_T - LENS_POCKET_D >= 2.5, "lid too thin under lens pocket"
    assert LID_T - SCREW_HEAD_DEPTH >= 2.0, "lid too thin under screw heads"


def cavity_outline(wp: cq.Workplane) -> cq.Workplane:
    """Closed wire of the cavity shape (rectangle with chamfered corners)."""
    a, b, c = CAV_L / 2, CAV_W / 2, CAV_CHAMFER
    pts = [
        (a - c, b), (-(a - c), b), (-a, b - c), (-a, -(b - c)),
        (-(a - c), -b), (a - c, -b), (a, -(b - c)), (a, b - c),
    ]
    return wp.polyline(pts).close()


def outer_body(height: float) -> cq.Workplane:
    return (
        cq.Workplane("XY")
        .rect(OUTER_L, OUTER_W)
        .extrude(height)
        .edges("|Z")
        .fillet(OUTER_R)
    )


SCREW_POSITIONS = [
    (sx * SCREW_X, sy * SCREW_Y) for sx in (1, -1) for sy in (1, -1)
]


def make_base() -> cq.Workplane:
    base = outer_body(BASE_H)

    # Cavity
    cavity = cavity_outline(cq.Workplane("XY").workplane(offset=FLOOR_T)).extrude(
        BASE_H - FLOOR_T
    )
    base = base.cut(cavity)

    # Seal groove: ring between two offsets of the cavity outline
    top = cq.Workplane("XY").workplane(offset=BASE_H - GROOVE_D)
    ring_outer = cavity_outline(top).offset2D(GROOVE_OUT, "arc").extrude(GROOVE_D)
    ring_inner = cavity_outline(top).offset2D(GROOVE_IN, "arc").extrude(GROOVE_D)
    base = base.cut(ring_outer.cut(ring_inner))

    # Heat-set insert holes (blind, from the top)
    inserts = (
        cq.Workplane("XY")
        .workplane(offset=BASE_H - INSERT_HOLE_DEPTH)
        .pushPoints(SCREW_POSITIONS)
        .circle(INSERT_HOLE_D / 2)
        .extrude(INSERT_HOLE_DEPTH)
    )
    base = base.cut(inserts)

    # Button bore through the +Y long wall
    bore = (
        cq.Workplane("XZ", origin=(BTN_X, OUTER_W / 2 + 1, BTN_Z))
        .circle(BORE_D / 2)
        .extrude(WALL_SIDE + 2)
    )
    base = base.cut(bore)

    # Vent hole through the -Y long wall (vent sticker goes on the inside face)
    vent = (
        cq.Workplane("XZ", origin=(0, -CAV_W / 2 + 1, VENT_Z))
        .circle(VENT_HOLE_D / 2)
        .extrude(WALL_SIDE + 2)
    )
    base = base.cut(vent)

    return base


def make_lid() -> cq.Workplane:
    lid = outer_body(LID_T)

    # See-through window
    window = (
        cq.Workplane("XY")
        .rect(WINDOW_L, WINDOW_W)
        .extrude(LID_T)
        .edges("|Z")
        .fillet(WINDOW_R)
    )
    lid = lid.cut(window)

    # Lens pocket on the outside (top) face
    pocket = (
        cq.Workplane("XY")
        .workplane(offset=LID_T - LENS_POCKET_D)
        .rect(LENS_L, LENS_W)
        .extrude(LENS_POCKET_D)
        .edges("|Z")
        .fillet(LENS_R)
    )
    lid = lid.cut(pocket)

    # Screw clearance holes + counterbores for the heads
    holes = (
        cq.Workplane("XY")
        .pushPoints(SCREW_POSITIONS)
        .circle(SCREW_CLEAR_D / 2)
        .extrude(LID_T)
    )
    counterbores = (
        cq.Workplane("XY")
        .workplane(offset=LID_T - SCREW_HEAD_DEPTH)
        .pushPoints(SCREW_POSITIONS)
        .circle(SCREW_HEAD_D / 2)
        .extrude(SCREW_HEAD_DEPTH)
    )
    return lid.cut(holes).cut(counterbores)


def make_plunger() -> cq.Workplane:
    """Built along +Z: nub, flange (inside), shaft through the wall, tip outside."""
    shaft_len = WALL_SIDE + PROTRUDE
    nub = cq.Workplane("XY").circle(NUB_D / 2).extrude(NUB_L)
    flange = (
        cq.Workplane("XY").workplane(offset=NUB_L).circle(FLANGE_D / 2).extrude(FLANGE_T)
    )
    shaft = (
        cq.Workplane("XY")
        .workplane(offset=NUB_L + FLANGE_T)
        .circle(SHAFT_D / 2)
        .extrude(shaft_len)
        .faces(">Z")
        .edges()
        .fillet(0.6)
    )
    plunger = nub.union(flange).union(shaft)

    # O-ring groove in the middle of the wall
    groove_z = NUB_L + FLANGE_T + WALL_SIDE / 2 - ORING_GROOVE_W / 2
    groove = (
        cq.Workplane("XY")
        .workplane(offset=groove_z)
        .circle(SHAFT_D / 2 + 1)
        .circle(ORING_GROOVE_D / 2)
        .extrude(ORING_GROOVE_W)
    )
    return plunger.cut(groove)


def main():
    check_geometry()
    EXPORT_DIR.mkdir(exist_ok=True)
    parts = {
        "gasket_test_base": make_base(),
        "gasket_test_lid": make_lid(),
        "gasket_test_plunger": make_plunger(),
    }
    for name, part in parts.items():
        cq.exporters.export(part, str(EXPORT_DIR / f"{name}.step"))
        cq.exporters.export(
            part, str(EXPORT_DIR / f"{name}.stl"), tolerance=0.02, angularTolerance=0.1
        )
        print(f"exported {name}")


if __name__ == "__main__":
    main()
