"""Build the private solo fixture for Test-TransitionRoom.ps1. Companions can freeze travel.

Both load doors point at each other, with the same intermediate CELL in XTEL.
The two doors inside the chamber have no authored teleport. The game has to
find them by their distinct DOOR bases and install both links itself.
"""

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


def cell(number: int) -> bytes:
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
        (b"XCIM", struct.pack("<I", 0x0003D205)),  # LGT_LUT_Int_Gen_v05_curve
        (b"XEMP", b"Data\\Textures\\cubemaps\\blackcube.dds\0"),
    ])
    persistent, temporary = [], []

    def place(base, x, y, z=0, yaw=0, *, ref=None, extra=()):
        local = ref if ref is not None else 0x830 + number * 0x40 + len(temporary)
        position = struct.pack("<6f", x + ORIGINS[number], y, z, 0, 0, yaw)
        items = [(b"NAME", struct.pack("<I", base)), *extra, (b"DATA", position)]
        records = persistent if ref is not None else temporary
        records.append(pack_record(b"REFR", LOCAL | local, VERSION, items, flags=0x400 if ref is not None else 0))

    def shell(y):
        # The deck spans four metres from its SW corner. Its underside also
        # forms the ceiling. Each active cell supplies its own walkable floor.
        place(DECK, -2, y - 2)
        place(DECK, -2, y - 2, 4.6 + SILL)
        place(WALL, -2, y - 2, SILL, yaw=-math.pi / 2)
        place(WALL, 2, y + 2, SILL, yaw=math.pi / 2)

    # Walk along +Y from A and -Y from B. Both the projection and the
    # destination arrival pose use this exact translation of the room.
    middle = (2, -2, 0)[number]
    shell(middle)
    for offset, light in zip((-4, 0, 4), LIGHTS):
        place(light, 0, middle + offset, 2.8)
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
        box = struct.pack("<7fI", 1.7, 1.7, 3, 0.8, 0.3, 0.2, 0.3, 1)
        place(BOUND, 0, 0, ref=0x822, extra=[(b"XPRM", box)])
    else:
        center = -middle
        shell(center)
        direction = 1 if number == 0 else -1
        # XTEL destination, arrival pose facing away from door, ordinary flags, transition CELL.
        teleport = struct.pack("<I6fII", LOCAL | (0x811 - number), ORIGINS[1 - number], -center, 0.1,
                               0, 0, number * math.pi, 0, LOCAL | ROOM)
        place(DOORS[number], 0, 0, SILL, yaw=direction * math.pi / 2, ref=0x810 + number, extra=[(b"XTEL", teleport)])
        place(0x32, 0, center, 0.1, number * math.pi, ref=0x820 + number)  # COCMarkerHeading
        place(WALL, -2, 2 * center, SILL)
        place((0x0012B4A8, 0x001E4FD7)[number], -1.1 * direction, center * 1.5)  # wood / Crimson Fleet

    children = group(cell_id, 8, b"".join(persistent)) + group(cell_id, 9, b"".join(temporary))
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


def build() -> bytes:
    groups = pack_group(b"STAT", [closed_door()]) + pack_group(b"CELL", [cell(n) for n in range(3)])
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
    payload = build()
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    OUTPUT.write_bytes(payload)
    print(f"Built {OUTPUT} ({len(payload)} bytes)")
