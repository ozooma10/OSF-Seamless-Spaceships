"""Build the private solo fixture for Test-TransitionRoom.ps1. Companions can freeze travel.

Both load doors point at each other, with the same intermediate CELL in XTEL.
The two doors inside the chamber have no authored teleport. The game has to
find them by their distinct DOOR bases and install both links itself.
"""

import argparse
import math
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "profiling"))
from pack_ships import fields, pack_group, pack_record

OUTPUT = ROOT / "build" / "airlock-proof" / "OSFTransitionRoom.esm"
VERSION = 581
LOCAL = 0x01000000  # Starfield.esm is the only master
ROOM = 0x802
DOOR_SCENERY = LOCAL | 0x803
SHIP_FLOOR = LOCAL | 0x804
DOORS = (0x0025ECD5, 0x00245B8E)  # GenIntRmSmWallMid_DoorA00 and DoorA01
# A close callback can run on a chamber door before the player has changed
# cells. Keep the raw player coordinates outside the other cells' door boxes.
ORIGINS = (16, -16, 0)
BOUND = 0x0009C014  # TransitionCellBound
DECK = 0x0003A278  # BKit_Floor04x04_01 starts at its southwest corner
WALL = 0x00052D3B  # GenIntParSmWallA_MidFull01, 4 m along local X
FRAME = 0x00052D3A  # GenIntParSmWallA_MidFull_ExSm01
# Warm at A, neutral in the lock and cool at B. Give the closed door the
# same light from either side regardless of which room currently owns it.
LIGHTS = (0x00079324, 0x003250F9, 0x000E6F6F)
SILL = -0.06  # recess the raised threshold under the continuous deck


def group(label: int, kind: int, body: bytes) -> bytes:
    return struct.pack("<4sIIIII", b"GRUP", 24 + len(body), label, kind, 0, 0) + body


def closed_door() -> bytes:
    # Both door bases use this mesh. The far end of an endpoint's copy of the
    # chamber needs a closed leaf without an activation prompt or a third exit.
    model = rb"Architecture\Generic\Animated\Doors\GenIntRmSmWallMid_DoorA00\GenIntRmSmWallMid_DoorA00.nif"
    return pack_record(b"STAT", DOOR_SCENERY, VERSION, [
        (b"EDID", b"OSFTransitionClosedDoor\0"),
        (b"OBND", struct.pack("<6f", -.08, -1.08, -.08, .08, 1.08, 2.68)),
        (b"ODTY", bytes(4)),
        (b"BFCB", b"BGSKeywordForm_Component\0"),
        (b"BFCE", b""),
        (b"MODL", model + b"\0"),
        (b"FLLD", struct.pack("<I", 1)),
        (b"DNAM", struct.pack("<2f", 1, 1)),
    ])


def cell(number: int, docked: bool, floor=DECK) -> bytes:
    local_id = 0x800 + number
    cell_id = LOCAL | local_id
    name = ("A", "B", "Room")[number]
    # Zero ambient and a local light. Same XCLL layout as CityNewAtlantisKidStuffApartment.
    lighting = struct.pack("<28xf24xI48x", 1.0, 0xA1000)
    interior = pack_record(b"CELL", cell_id, VERSION, [
        (b"EDID", f"OSFTransition{name}\0".encode()),
        (b"FULL", f"Transition Test {name}\0".encode()),
        (b"DATA", struct.pack("<I", 1)),  # ordinary interior
        (b"XCLL", lighting),
        (b"LTMP", bytes(4)),
        (b"XCLW", struct.pack("<I", 0x7F7FFFFF)),
        (b"XILS", struct.pack("<f", 1)),
        (b"XCIM", struct.pack("<I", 0x7CCC9 if docked else 0x0003D205)),
        (b"XEMP", b"Data\\Textures\\cubemaps\\blackcube.dds\0"),
    ])
    persistent, temporary = [], []
    # Both endpoint kits start in holding cells. Move their persistent refs
    # into the live interiors once the active ports are known.
    kit = docked and local_id != ROOM
    count = 0

    def place(base, x, y, z=0, yaw=0, *, ref=None, components=(), extra=()):
        nonlocal count
        if kit and ref is None:
            ref = 0x830 + number * 0x40 + count
            count += 1
        local = ref if ref is not None else 0x830 + number * 0x40 + len(temporary)
        origin = 0 if docked else ORIGINS[number]
        position = struct.pack("<6f", x + origin, y, z, 0, 0, yaw)
        items = [*components, (b"NAME", struct.pack("<I", base)), *extra, (b"DATA", position)]
        records = persistent if ref is not None else temporary
        records.append(pack_record(b"REFR", LOCAL | local, VERSION, items, flags=0x400 if ref is not None else 0))

    def shell(y):
        # The deck spans four metres from its SW corner. Its underside also
        # forms the ceiling. Each active cell supplies its own walkable floor.
        place(floor, -2, y - 2)
        width = 1.13 if docked else 2
        place(DECK, -2, y - 2, 3.25 if docked else 4.6 + SILL)
        place(WALL, -width, y - 2, SILL, yaw=-math.pi / 2)
        place(WALL, width, y + 2, SILL, yaw=math.pi / 2)

    # Walk along +Y from A and -Y from B. Both the projection and the
    # destination arrival pose use this exact translation of the room.
    middle = (2, -2, 0)[number]
    shell(middle)
    if docked and number != 0:
        # Silent Runner's fore passage already supplies this lining on side A.
        place(0x1E0501, 0, middle - 1.6, 1.1609, ref=0x823 if number == 2 else None)
    for offset, light in zip((-4, 0, 4), LIGHTS):
        if docked:
            # The unowned chamber has no surrounding light sources.
            light = 0x2997EA if local_id == ROOM else 0x27BB
        place(light, 0, middle + offset, 2.0 if docked else 2.8)
    if docked:
        # PostEffectVolume, following the station's image-space-only volume
        # 001BFFA9. Use a box over the passage and a common fixed exposure.
        volume = struct.pack("<II22f", 1, 5, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
                             1, 1, 1, 1.12, 3.2, 1.3)
        effect = struct.pack("<5I4fI3fI6fBf", 0, 0, 0x7CCC9, 0, 3, .5, 1, .2, 1, 0, 1, 1, 1, 0,
                             1, 1, 0, 1, 1, 200, 0, .02)
        place(0x43, 0, middle, 1.15,
              components=[(b"BFCB", b"Volumes_Component\0"), (b"VLMS", volume), (b"BFCE", b"")],
              extra=[(b"XVL2", effect), (b"XVOI", struct.pack("<4f", 0, 0, 0, 1))])
    for side, base in enumerate(DOORS):
        direction = 1 if side == 0 else -1
        y = middle - 2 * direction
        place(FRAME, -2, y, SILL)
        if local_id == ROOM:
            place(base, 0, y, SILL, yaw=direction * math.pi / 2, ref=0x812 + side)
        elif side != number:
            place(DOOR_SCENERY, 0, y, SILL, yaw=direction * math.pi / 2)

    if local_id == ROOM:
        # XPRM stores half-extents. The loader doubles them before constructing the box.
        # Only include the usable part of the dock. The origin of the ship's
        # corridor mesh itself lies 1.6 m from the chamber center.
        extent = (0.7, 1.25, 2.0) if docked else (1.7, 1.7, 3)
        box = struct.pack("<7fI", *extent, 0.8, 0.3, 0.2, 0.3, 1)
        place(BOUND, 0, 0, ref=0x822, extra=[(b"XPRM", box)])
    else:
        center = -middle
        if not kit:
            shell(center)
        direction = 1 if number == 0 else -1
        # XTEL destination, arrival pose facing away from door, ordinary flags, transition CELL.
        teleport = struct.pack("<I6fII", LOCAL | (0x811 - number), ORIGINS[1 - number], -center, 0.1,
                               0, 0, number * math.pi, 0, LOCAL | ROOM)
        place(DOORS[number], 0, 0, SILL, yaw=direction * math.pi / 2, ref=0x810 + number, extra=[(b"XTEL", teleport)])
        if kit:
            if count != 11 + number or temporary:
                raise ValueError("Unexpected number of persistent dock fixtures")
        else:
            place(0x32, 0, center, 0.1, number * math.pi, ref=0x820 + number)  # COCMarkerHeading
            place(WALL, -2, 2 * center, SILL)
            place((0x0012B4A8, 0x001E4FD7)[number], -1.1 * direction, center * 1.5)  # wood / Crimson Fleet

    children = group(cell_id, 8, b"".join(persistent))
    if temporary:
        children += group(cell_id, 9, b"".join(temporary))
    # The three consecutive local IDs have distinct interior blocks.
    return group(local_id % 10, 2, group(local_id // 10 % 10, 3, interior + group(cell_id, 6, children)))


def records(data: bytes, start=0, end=None):
    """Walk the serialized groups and records, including the groups in the HEDR count."""
    end = len(data) if end is None else end
    while start < end:
        kind, size, _, form = struct.unpack_from("<4sIII", data, start)
        stop = start + size + (0 if kind == b"GRUP" else 24)
        if not start + 24 <= stop <= end:
            raise ValueError(f"Invalid {kind!r} length at {start}")
        if kind == b"GRUP":
            yield kind, None, None
            yield from records(data, start + 24, stop)
        else:
            yield kind, form, dict(fields(data[start + 24:stop]))
        start = stop


def build(docked=False, *, ship_floor=None, inset_chamber=False) -> bytes:
    scenery = [closed_door()]
    if inset_chamber and ship_floor is None:
        raise ValueError("The chamber control requires the inset ship floor")
    if ship_floor is not None:
        if not docked:
            raise ValueError("The ship floor requires the docked fixture")
        scenery.append(pack_record(b"STAT", SHIP_FLOOR, VERSION, ship_floor))
    ship = cell(0, docked, SHIP_FLOOR if ship_floor is not None else DECK)
    chamber = cell(2, docked, SHIP_FLOOR if inset_chamber else DECK)
    groups = pack_group(b"STAT", scenery) + pack_group(b"CELL", [ship, cell(1, docked), chamber])
    rows = list(records(groups))
    entries = {form & 0xFFFFFF: values for _, form, values in rows if form is not None}
    if len(entries) != sum(form is not None for _, form, _ in rows):
        raise ValueError("Duplicate reference or cell ID")
    for side, base in enumerate(DOORS):
        outer, inner = entries[0x810 + side], entries[0x812 + side]
        if outer[b"NAME"] != inner[b"NAME"] or inner[b"NAME"] != struct.pack("<I", base) or b"XTEL" in inner:
            raise ValueError("Chamber doors must match the exterior doors by base and start unlinked")
        target, flags, room = struct.unpack("<I24xII", outer[b"XTEL"])
        if (target, flags, room) != (LOCAL | (0x811 - side), 0, LOCAL | ROOM):
            raise ValueError("Wrong XTEL destination or transition room")
    return pack_record(b"TES4", 0, VERSION, [
        (b"HEDR", struct.pack("<fII", 0.96, len(rows), max(entries) + 1)),
        (b"CNAM", b"OSF\0"),
        (b"MAST", b"Starfield.esm\0"),
        (b"BNAM", b"Main\0"),
        (b"INCC", bytes(4)),
    ], flags=1) + groups


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--docked", action="store_true", help="Prepare movable fixtures for the docked ship test")
    args = parser.parse_args()
    payload = build(args.docked)
    output = OUTPUT.with_name("OSFDockedRoom.esm") if args.docked else OUTPUT
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(payload)
    print(f"Built {output} ({len(payload)} bytes)")
