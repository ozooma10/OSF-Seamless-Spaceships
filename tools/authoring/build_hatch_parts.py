"""Builds what an open ladder hatch needs besides the game's own models. src/EngineHatchParts.cpp puts it into the inside hatch.

- HatchLadder replaces LadderMesh:0 of ShipFloorLoadHatch. That one has to be hidden, because it also holds a black plate across
  the shaft: the inner rails, three rungs, both ring frames and two wall panels would go with it.
- HatchLadderTop is two more rungs. It rests inside the ladder and comes up with the lid, as the rungs of the game's own
  ladders end 1.75 m above the floor and those of the hatch at 1.25 m.
- HatchShaft<height in cm> closes the shaft between the two hatches, one for each height the game's landing bays have.

All sizes are in metres in the space of the inside hatch: the floor is at z = 0 and the ladder at +y. They follow the hatch, so
its decals and lamps still sit on the surfaces. Nothing here is copied: the materials and the cloth panels are used by name, from
the player's own game files.

    python tools/authoring/build_hatch_parts.py    (needs numpy)
"""
import math

import numpy as np

from model_writer import BEVEL, Mesh, material_hash, remove_unused_geometry, write_model

PLASTIC = rb"Materials\Ships\Interior\Nova\ShipPlasticShinyGray01.mat"
CLOTH = rb"Materials\Ships\Discovery\ShipClothPanel01.mat"
CLOTH_MESH = rb"e13112fa3289f765343c\fb34976ce05e2b7e3d56", 4197, 810  # Name, indices and vertices, as in the hatch.
CLOTH_BOUNDS = (0.001, 0.0, 0.203), (0.776, 0.774, 0.175)
CLOTH_LOCAL_Z = -0.4775  # Where the hatch has it, from z = -0.45 to -0.10.

BOTTOM = -0.5  # Of the inside hatch.
OUTSIDE_LADDER_TOP, OUTSIDE_WALL_TOP, OUTSIDE_LAST_RUNG = 2.891, 2.929, 2.883  # Above the foot of the outside hatch.
OUTSIDE_LID = 2.889, 2.929
# Nova NG-6, both Deimos 120LD and Hope 4, each with how far the lid outside rises before it slides, as in FindShaftModel.
SHAFTS = {3.50: 0.0, 3.55: 0.0, 4.05: 0.267}
RUNG_SPACING = 0.25
TOP_RISE = 0.5  # kLadderTopRiseMeters in EngineHatchParts.cpp

RAIL_Y = 0.6652, 0.7339
INNER_RAIL = 0.2767, 0.3049
OUTER_RAILS = (0.340, 0.391), (0.448, 0.476)
RUNG_Y = 0.680, 0.7204
RUNG_HALF_HEIGHT = 0.01765

# A quarter of a round corner, as the hatch has them.
CORNER = (1, 0), (0.958, 0.212), (0.877, 0.407), (0.757, 0.586), (0.586, 0.757), (0.407, 0.877), (0.212, 0.958), (0, 1)
OPENING, FLANGE = 0.739, 0.941  # Half the width of the hole, and of the frames around it.


class HatchMesh(Mesh):
    def ring(self, section):
        """A band around the hole for every step of the section, a list of (half width, z) from the bottom up. It faces the hole."""
        for (half_a, z_a), (half_b, z_b) in zip(section, section[1:]):
            out, up = z_a - z_b, half_b - half_a
            length = math.hypot(out, up)
            a, b = outline(half_a), outline(half_b)
            for i, (p, q, r, s) in enumerate(zip(a, a[1:] + a[:1], b[1:] + b[:1], b)):
                normals = [(n[0] * out / length, n[1] * out / length, up / length) for _, n in (p, q, r, s)]
                self.face([(*p[0], z_a), (*q[0], z_a), (*r[0], z_b), (*s[0], z_b)], normals,
                          (0, 0, 1) if abs(out) > abs(up) else (q[0][0] - p[0][0], q[0][1] - p[0][1], 0))


def outline(half):
    """The corners of a square hole with round corners, and which way is out there."""
    straight = 0.569 + (half - OPENING) / (FLANGE - OPENING) * 0.019
    radius = half - straight
    points = []
    for turn in range(4):
        for x, y in CORNER:
            place = (straight + radius * x, straight + radius * y)
            out = (x / math.hypot(x, y), y / math.hypot(x, y))
            for _ in range(turn):
                place, out = (-place[1], place[0]), (-out[1], out[0])
            points.append((place, out))
    return points


def mirrored(pair):
    return (pair, (-pair[1], -pair[0]))


def rails(mesh, pairs, low, high, bevel_ends=False):
    ends = () if bevel_ends else ((2, -1), (2, 1))
    for pair in pairs:
        for left, right in mirrored(pair):
            mesh.box((left, RAIL_Y[0], low), (right, RAIL_Y[1], high), without=ends)


def rung(mesh, z, slimmer=0.0):
    mesh.box((-INNER_RAIL[0], RUNG_Y[0] + slimmer, z - RUNG_HALF_HEIGHT + slimmer),
             (INNER_RAIL[0], RUNG_Y[1] - slimmer, z + RUNG_HALF_HEIGHT - slimmer), along=(1, 0, 0), without=((0, -1), (0, 1)))


def clamps(mesh, z):
    """What holds the three rails of a side together."""
    for side in (-1, 1):
        mesh.disc(side * 0.4195, 0.700, z, 0.0585, 0.057)
        left, right = sorted((side * 0.305, side * 0.340))
        mesh.box((left, RUNG_Y[0], z - 0.057), (right, RUNG_Y[1], z + 0.057), without=((0, -1), (0, 1)))


def panels(mesh, low, high):
    """The walls behind the ladder and opposite it. The cloth covers the rest."""
    half = [(0.0, 0.767), (0.229, 0.767), (0.229, 0.744), (0.235, 0.739), (0.375, 0.739), (0.380, 0.744), (0.380, 0.767), (0.572, 0.767),
            (0.572, 0.775)]
    mesh.wall([(x, y) for x, y in reversed(half)] + [(-x, y) for x, y in half[1:]], low, high)
    mesh.wall([(-0.225, -0.775), (-0.225, -0.757), (-0.220, -0.752), (0.220, -0.752), (0.225, -0.757), (0.225, -0.775)], low, high)


def collar(low, high, behind):
    """A solid stretch of wall, set off from what is behind it."""
    return [(behind, low), (OPENING + 0.005, low), (OPENING, low + BEVEL), (OPENING, high - BEVEL), (OPENING + 0.005, high), (behind, high)]


def build_ladder():
    mesh = HatchMesh()
    rails(mesh, [INNER_RAIL], BOTTOM, 1.2851, bevel_ends=True)
    for z in (-0.4900, -0.24575, 0.0025):
        rung(mesh, z)
    clamps(mesh, 0.498)
    for left, right in mirrored((0.257, 0.482)):
        mesh.box((left, 0.633, -0.480), (right, 0.775, -0.414), without=((1, 1), (2, -1)))
    # The hatch has no underside there, as its plate hides it.
    mesh.ring([(FLANGE, -0.495), (OPENING, -0.495), (OPENING, -0.4545), (OPENING + 0.005, -0.450), (FLANGE, -0.450)])
    mesh.ring(collar(-0.0995, -0.0745, FLANGE))
    panels(mesh, -0.450, -0.100)
    return mesh


def build_ladder_top():
    """At rest every surface is a millimetre inside the ladder, so none of it shows."""
    slimmer = 0.001
    mesh = HatchMesh()
    for left, right in mirrored(INNER_RAIL):
        mesh.box((left + slimmer, RAIL_Y[0] + slimmer, 1.2851 - TOP_RISE - 0.02), (right - slimmer, RAIL_Y[1] - slimmer, 1.2851 - slimmer),
                 without=((2, -1),))
    for z in (1.0005, 1.2495):
        rung(mesh, z, slimmer)
    return mesh


def build_shaft(height, lid_rise):
    """Returns the mesh, and how far below its place in the hatch another ring of cloth goes, if there is room for one.

    A lid that rises needs a slot in the walls to slide into. There the slot takes the place of the solid wall above the cloth.
    """
    mesh = HatchMesh()
    low = OUTSIDE_WALL_TOP - height
    high = -0.495
    rails(mesh, [INNER_RAIL, *OUTER_RAILS], OUTSIDE_LADDER_TOP - height, BOTTOM)
    first = OUTSIDE_LAST_RUNG - height
    steps = round((-0.49 - first) / RUNG_SPACING)
    for step in range(1, steps):
        rung(mesh, first + (-0.49 - first) * step / steps)
    cloth = CLOTH_BOUNDS[1][2] * 2
    if high - low < cloth + 0.1:
        mesh.ring(collar(low, high, FLANGE))
        return mesh, None
    if lid_rise:
        slot = OUTSIDE_LID[0] + lid_rise - height - 0.006, OUTSIDE_LID[1] + lid_rise - height + 0.002
        ledge = slot[1] + 0.010
        top = ledge + cloth
        assert high <= top < high + 0.005, "The cloth has to end in the hatch above"
        mesh.ring(collar(low, slot[0], FLANGE))
        mesh.ring([(0.795, slot[0]), (0.795, top)])
        mesh.ring(collar(slot[1], ledge, FLANGE))
    else:
        top = high - 0.110
        mesh.ring(collar(top, high, FLANGE))
        mesh.ring([(0.795, top - cloth), (0.795, top)])
        mesh.ring(collar(low, top - cloth, FLANGE))
    panels(mesh, top - cloth, top)
    clamps(mesh, top - cloth / 2)
    return mesh, top + 0.100


assert material_hash(CLOTH) == 0x9116AECA, "The hatch has this number for its cloth"


def main():
    def add(name, mesh, cloth_z=None):
        pieces = [(mesh, PLASTIC, 0.0)]
        if cloth_z is not None:
            pieces.append((*CLOTH_MESH, *map(np.array, CLOTH_BOUNDS), CLOTH, CLOTH_LOCAL_Z + cloth_z))
        write_model(name, pieces)

    add("HatchLadder", build_ladder())
    add("HatchLadderTop", build_ladder_top())
    for height, lid_rise in SHAFTS.items():
        add(f"HatchShaft{round(height * 100)}", *build_shaft(height, lid_rise))
    remove_unused_geometry()


if __name__ == "__main__":
    main()
