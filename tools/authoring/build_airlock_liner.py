"""Builds the inside of the docked airlock. tools/authoring/build_airlock_plugin.py puts one into each of its three rooms.

The player sees the ship's copy of the airlock, then the airlock itself, then the station's copy, and must not notice. So all
three have the same liner, and it is narrow enough to hide whatever corridor the ship and the station have around it. What was
measured in the game's own models sets the profile, as half width and height above the deck:

- Silent Runner (HopeTech spine 001E0501) leaves 0.591 at the lamps near its floor, 0.715 above them, 0.625 at 1.83 and 1.94 below
  its ceiling. Stronghold (ShipCrossPassMid 00392EAC) leaves 0.753.
- HopeTech and Taiyo habs have a rim 0.020 high across the passage, 3.17 from the docking door. The broad ribs cover it for both
  docking doors, whose airlocks start 4.60 and 4.75 away from them.

All sizes are in metres. The passage runs along y with a door at either end, the middle of the floor is the origin, and z = 0 is the
deck. The liner has no collision of its own, and the walls behind it are the game's.

    python tools/authoring/build_airlock_liner.py    (needs numpy)
"""

import numpy as np

from model_writer import Mesh, remove_unused_geometry, write_model

NAME = "AirlockLiner"
MATERIALS = {
    "floor": rb"Materials\Ships\Interior\Nova\ShipPlasticTexturedGray.mat",
    "wall": rb"Materials\Ships\Interior\Nova\ShipPlasticTexturedWhite.mat",
    "trim": rb"Materials\Ships\Interior\Nova\ShipPlasticTexturedMedGray.mat",
    "glow": rb"Materials\Ships\Interior\ShipGlowWhite.mat",
}

MIDDLE_Z = 1.1  # The corners are kept relative to the middle of the model.
HALF_LENGTH = 2.0  # Up to the middle of the door
END = 1.915  # Clears the door's handles, which stand out 0.078
REVEAL = 1.958  # Between its handles the closed door is 0.040 thick at most
SILL_END = 1.968
SILL_HALF_WIDTH = 0.98
# The door's opening is 1.98 wide and ends 2.23 above the deck.
BULKHEAD_HALF_WIDTH, BULKHEAD_LOW, BULKHEAD_HIGH = 1.02, -0.06, 2.27

# What each stretch of the profile is made of, from the floor up
PANEL = [(0.575, 0.012), (0.575, 0.110), (0.690, 0.125), (0.690, 1.740), (0.677, 1.752), (0.618, 1.808), (0.605, 1.820), (0.545, 1.885)]
PANEL_KINDS = ["trim", "trim", "wall", "trim", "glow", "trim", "trim", "trim"]
RIB = [(0.560, 0.024), (0.560, 0.110), (0.660, 0.125), (0.660, 1.728), (0.648, 1.738), (0.595, 1.787), (0.583, 1.798), (0.530, 1.860)]
RIBS = [(-END, -1.815), (-0.665, -0.400), (0.400, 0.665), (1.815, END)]


def outline(profile):
    """Both sides and the ceiling. The floor closes it."""
    return [*profile, *((-x, z) for x, z in reversed(profile))]


def band(meshes, profile, kinds, start, end):
    line = outline(profile)
    sides = [*kinds, *reversed(kinds[:-1]), "floor"]  # The last kind is the ceiling, which there is only once.
    for kind, (xa, za), (xb, zb) in zip(sides, line, line[1:] + line[:1], strict=True):
        normal = np.array([za - zb, 0, xb - xa])
        if normal @ np.array([xa + xb, 0, za + zb - 2]) > 0:
            normal = -normal
        meshes[kind].face([(xa, start, za), (xa, end, za), (xb, end, zb), (xb, start, zb)], [normal] * 4, (0, 1, 0))


def rib_side(mesh, y, facing):
    inner, outer = outline(RIB), outline(PANEL)
    for i, j in zip(range(len(inner)), [*range(1, len(inner)), 0]):
        mesh.face([(x, y, z) for x, z in (inner[i], inner[j], outer[j], outer[i])], [(0, facing, 0)] * 4, (0, 0, 1))


def bulkhead(mesh, facing):
    """Closes the door's opening around the passage."""
    def plate(points):
        mesh.face([(x, facing * END, z) for x, z in points], [(0, facing, 0)] * len(points), (0, 0, 1))

    wide, low, high = BULKHEAD_HALF_WIDTH, RIB[0][1], RIB[-1][1]
    plate([(-wide, BULKHEAD_LOW), (wide, BULKHEAD_LOW), (wide, low), (-wide, low)])
    plate([(-wide, high), (wide, high), (wide, BULKHEAD_HIGH), (-wide, BULKHEAD_HIGH)])
    for side in (-1, 1):
        for (xa, za), (xb, zb) in zip(RIB, RIB[1:]):
            plate([(side * xa, za), (side * xb, zb), (side * wide, zb), (side * wide, za)])


def sill(mesh, facing):
    """The floor up to the door's leaf, and down into its threshold."""
    near, far, top = facing * END, facing * SILL_END, PANEL[0][1]
    ends = (-SILL_HALF_WIDTH, SILL_HALF_WIDTH, SILL_HALF_WIDTH, -SILL_HALF_WIDTH)
    mesh.face([(x, y, top) for x, y in zip(ends, (near, near, far, far))], [(0, 0, 1)] * 4, (1, 0, 0))
    mesh.face([(x, far, z) for x, z in zip(ends, (BULKHEAD_LOW, BULKHEAD_LOW, top, top))], [(0, facing, 0)] * 4, (1, 0, 0))


def build_liner():
    meshes = {kind: Mesh() for kind in MATERIALS}
    ribs = ["trim"] * len(PANEL_KINDS)
    for start, end in RIBS:
        band(meshes, RIB, ribs, start, end)
    for (_, start), (end, _) in zip(RIBS, RIBS[1:]):
        band(meshes, PANEL, PANEL_KINDS, start, end)
        rib_side(meshes["trim"], start, 1)
        rib_side(meshes["trim"], end, -1)
    for facing in (-1, 1):
        band(meshes, RIB, ribs, *sorted((facing * END, facing * REVEAL)))  # No slit next to the leaf
        bulkhead(meshes["trim"], facing)
        sill(meshes["trim"], facing)
    return meshes


def main():
    meshes = build_liner()
    for mesh in meshes.values():
        mesh.move((0, 0, -MIDDLE_Z))
    write_model(NAME, [(mesh, MATERIALS[kind], MIDDLE_Z) for kind, mesh in meshes.items()], bsx_flags=0)
    remove_unused_geometry()


if __name__ == "__main__":
    main()
