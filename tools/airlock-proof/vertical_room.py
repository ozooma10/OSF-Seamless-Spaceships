"""Build the private vertical-hatch transitionCell feasibility prototype (Milestone 4).

Pairs a vertical ceiling docking hatch (00009CF4 ShipDockingHatchCeiling01) on a
vertical-docker ship (Marathon 00055FBF) through an elevated L-chamber (CELL 01000802)
to a horizontal station door (00245B8E) at The Eye (00012894).

Keeps the exact persistent reference ID layout of OSFDockedRoom.esm so the existing
RoomObserver.dll mounts and logs both endpoints with zero C++ changes.
"""

import argparse
import math
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "profiling"))
from pack_ships import fields, pack_group, pack_record
from transition_room import (
    BOUND,
    DECK,
    DOOR_SCENERY,
    FRAME,
    LOCAL,
    ROOM,
    SILL,
    VERSION,
    WALL,
    closed_door,
    group,
    records,
)

OUTPUT = ROOT / "build" / "airlock-proof" / "vertical" / "OSFDockedRoom.esm"
VERT_HATCH = LOCAL | 0x825  # Clone of 00009CF4 ShipDockingHatchCeiling01 using SimpleOpenClose01.agx (stays kOpen)
HORIZ_DOOR = 0x00245B8E     # GenIntRmSmWallMid_DoorA01 (SimpleOpenClose01.agx, distinct from VERT_HATCH)
SHAFT_HEIGHT = 5.00         # Chamber floor sits 5.00 m above Marathon's deck (1.50 m above +3.50 m hab ceiling/docker cap)


def vertical_hatch_door() -> bytes:
    """Clone 00009CF4 ShipDockingHatchCeiling01 with SimpleOpenClose01.agx instead of SimpleOpenClose07_Load.agx.

    Live run 20270101-192823-539 proved that stock 00009CF4 (SimpleOpenClose07_Load.agx) enters
    HandleOpen (61401) without a loading screen, transitions kClosed (3) -> kOpening (2), and then
    auto-closes kOpening (2) -> kClosing (4) -> kClosed (3) after ~492 ms without ever reaching kOpen (1).
    Switching ANAM to SimpleOpenClose01.agx preserves the exact DockingHatchCeiling.nif mesh, skeleton,
    open/close animations and sounds while holding kOpen (1) until activated again to fire HandleClose (61402).
    """
    obnd = b"\xfe\x7f\x50\xbf\x02\x80\x50\xbf\x00\x00\x00\xb9\xfe\x1f\x71\x3f\x02\x80\x50\x3f\x33\x01\x66\x40"
    dosh = bytes.fromhex("db4180757c5b0a2e4d3ec7500420b9b0") + bytes(24)
    dcsh = bytes.fromhex("f34f9282b93ba215b45a6d556f155d83") + bytes(24)
    return pack_record(b"DOOR", VERT_HATCH, VERSION, [
        (b"EDID", b"OSFVerticalDockingHatch\0"),
        (b"OBND", obnd),
        (b"ODTY", bytes(4)),
        (b"BFCB", b"BGSAnimationGraph_Component\0"),
        (b"ANAM", b"AnimTextData\\Tables\\Graphs\\SimpleOpenClose01.agx\0"),
        (b"BNAM", b"ships\\interior\\animated\\dockinghatchceiling\\characterassets\\skeleton.rig\0"),
        (b"CNAM", b"ships\\interior\\animated\\dockinghatchceiling\\animations\0"),
        (b"BFCE", b""),
        (b"FULL", b"Vertical Docking Hatch\0"),
        (b"MODL", b"Ships\\Interior\\DockingHatchCeiling.nif\0"),
        (b"FLLD", struct.pack("<I", 1)),
        (b"KSIZ", struct.pack("<I", 1)),
        (b"KWDA", struct.pack("<I", 0x00014BD6)),
        (b"NTRM", struct.pack("<I", 0x00227D93)),
        (b"FTYP", struct.pack("<II", 0x002BADC2, 0x00045CC2)),
        (b"DOSH", dosh),
        (b"DCSH", dcsh),
        (b"FNAM", b"\x00"),
        (b"DEVT", struct.pack("<I", 1)),
        (b"ANAM", struct.pack("<I", 2)),
    ])


def vertical_cell(number: int) -> bytes:
    local_id = 0x800 + number
    cell_id = LOCAL | local_id
    name = ("A", "B", "Room")[number]
    lighting = struct.pack("<28xf24xI48x", 1.0, 0xA1000)
    interior = pack_record(b"CELL", cell_id, VERSION, [
        (b"EDID", f"OSFVertical{name}\0".encode()),
        (b"FULL", f"Vertical Transition Test {name}\0".encode()),
        (b"DATA", struct.pack("<I", 1)),
        (b"XCLL", lighting),
        (b"LTMP", bytes(4)),
        (b"XCLW", struct.pack("<I", 0x7F7FFFFF)),
        (b"XILS", struct.pack("<f", 1)),
        (b"XCIM", struct.pack("<I", 0x7CCC9)),
        (b"XEMP", b"Data\\Textures\\cubemaps\\blackcube.dds\0"),
    ])
    persistent, temporary = [], []
    kit = local_id != ROOM
    count = 0

    def place(base, x, y, z=0.0, yaw=0.0, *, ref=None, components=(), extra=()):
        nonlocal count
        if kit and ref is None:
            ref = 0x830 + number * 0x40 + count
            count += 1
        local = ref if ref is not None else 0x830 + number * 0x40 + len(temporary)
        position = struct.pack("<6f", x, y, z, 0.0, 0.0, yaw)
        items = [*components, (b"NAME", struct.pack("<I", base)), *extra, (b"DATA", position)]
        records = persistent if ref is not None else temporary
        records.append(pack_record(b"REFR", LOCAL | local, VERSION, items, flags=0x400 if ref is not None else 0))

    volume = struct.pack(
        "<II22f", 1, 5, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
        1, 1, 1, 1.65, 3.2, 1.9,
    )
    effect = struct.pack(
        "<5I4fI3fI6fBf", 0, 0, 0x7CCC9, 0, 3, 0.5, 1, 0.2, 1, 0, 1, 1, 1, 0,
        1, 1, 0, 1, 1, 200, 0, 0.02,
    )

    if number == 0:
        # Kit A mounts at Marathon end[0]: origin=(-4.6, 11.638, -1.25), yaw=+pi/2.
        # ToWorld(lx, ly, lz) = (-4.6 + ly, 11.638 - lx, -1.25 + lz), worldYaw = localYaw + pi/2.
        # Place elevated upper-chamber floor centered over (0, 11.638) at z=+5.00 m (world +3.75 m),
        # plus walls, ceiling, lights, volume, and the vertical ceiling hatch door 0x810 at (0, 11.638, -1.25).
        # Must total exactly 11 non-door pieces (0x830..0x83A) + door 0x810 for Dock::Place.
        place(DECK, 2.0, 2.6, SHAFT_HEIGHT, yaw=-math.pi / 2)               # 0: elevated floor
        place(DECK, 2.0, 2.6, SHAFT_HEIGHT + 3.25, yaw=-math.pi / 2)        # 1: elevated ceiling
        place(WALL, 2.0, 3.47, SHAFT_HEIGHT + SILL, yaw=math.pi)            # 2: +X side wall
        place(WALL, -2.0, 5.73, SHAFT_HEIGHT + SILL, yaw=0.0)               # 3: -X side wall
        for dy in (-1.0, 0.0, 1.0):                                         # 4, 5, 6: lights
            place(0x2997EA, -dy, 4.6, SHAFT_HEIGHT + 2.0)
        place(0x43, 0.0, 4.6, SHAFT_HEIGHT + 1.4,                           # 7: PostEffectVolume
              components=[(b"BFCB", b"Volumes_Component\0"), (b"VLMS", volume), (b"BFCE", b"")],
              extra=[(b"XVL2", effect), (b"XVOI", struct.pack("<4f", 0, 0, 0, 1))])
        place(FRAME, 2.0, 2.6, SHAFT_HEIGHT + SILL, yaw=-math.pi / 2)       # 8: far frame
        place(FRAME, -2.0, 2.6, SHAFT_HEIGHT + SILL, yaw=-math.pi / 2)      # 9: near frame
        place(DOOR_SCENERY, -2.0, 4.6, SHAFT_HEIGHT + SILL, yaw=0.0)        # 10: closed far door
        teleport = struct.pack(
            "<I6fII", LOCAL | 0x811, 0.0, 2.0, 0.1, 0.0, 0.0, 0.0, 0, LOCAL | ROOM,
        )
        place(VERT_HATCH, 0.0, 4.6, 0.0, yaw=-math.pi / 2, ref=0x810, extra=[(b"XTEL", teleport)])
        assert count == 11 and not temporary, f"Kit A expected 11 pieces, got {count}"

    elif number == 1:
        # Kit B mounts horizontally at The Eye end[1] (exact same 12-piece layout as OSFDockedRoom.esm).
        middle = -2.0
        place(DECK, -2.0, middle - 2.0)                                     # 0: floor
        place(DECK, -2.0, middle - 2.0, 3.25)                               # 1: ceiling
        place(WALL, -1.13, middle - 2.0, SILL, yaw=-math.pi / 2)            # 2: west wall
        place(WALL, 1.13, middle + 2.0, SILL, yaw=math.pi / 2)              # 3: east wall
        place(0x1E0501, 0.0, middle - 1.6, 1.166318)                        # 4: lining
        for offset in (-4.0, 0.0, 4.0):                                     # 5, 6, 7: lights
            place(0x2997EA, 0.0, middle + offset, 2.0)
        place(0x43, 0.0, middle, 1.4,                                       # 8: PostEffectVolume
              components=[(b"BFCB", b"Volumes_Component\0"), (b"VLMS", volume), (b"BFCE", b"")],
              extra=[(b"XVL2", effect), (b"XVOI", struct.pack("<4f", 0, 0, 0, 1))])
        place(FRAME, -2.0, middle - 2.0, SILL)                              # 9: far frame
        place(DOOR_SCENERY, 0.0, middle - 2.0, SILL, yaw=math.pi / 2)       # 10: closed far door
        place(FRAME, -2.0, middle + 2.0, SILL)                              # 11: near frame
        teleport = struct.pack(
            "<I6fII", LOCAL | 0x810, 0.0, 4.6, SHAFT_HEIGHT + 0.1, 0.0, 0.0, math.pi, 0, LOCAL | ROOM,
        )
        place(HORIZ_DOOR, 0.0, 0.0, SILL, yaw=-math.pi / 2, ref=0x811, extra=[(b"XTEL", teleport)])
        assert count == 12 and not temporary, f"Kit B expected 12 pieces, got {count}"

    else:
        # Elevated L-chamber (CELL 01000802): floor at z=0.0, vertical ceiling hatch RA (00009CF4)
        # anchored at (0, 0, -SHAFT_HEIGHT) so 61379 projects the chamber +3.50 m above Marathon's
        # floor, and horizontal door RB (00245B8E) at (0, +2.0, SILL) matching The Eye's Kit B.
        place(DECK, -2.0, -2.0, 0.0)
        place(DECK, -2.0, -2.0, 3.25)
        place(WALL, -1.13, -2.0, SILL, yaw=-math.pi / 2)
        place(WALL, 1.13, 2.0, SILL, yaw=math.pi / 2)
        place(WALL, -2.0, -2.0, SILL, yaw=0.0)
        for offset in (-1.0, 0.0, 1.0):
            place(0x2997EA, 0.0, offset, 2.0)
        place(0x43, 0.0, 0.0, 1.4,
              components=[(b"BFCB", b"Volumes_Component\0"), (b"VLMS", volume), (b"BFCE", b"")],
              extra=[(b"XVL2", effect), (b"XVOI", struct.pack("<4f", 0, 0, 0, 1))])
        place(FRAME, -2.0, 2.0, SILL)
        # Inner Door A: vertical ceiling hatch (00009CF4) at z = -SHAFT_HEIGHT, yaw = 0
        place(VERT_HATCH, 0.0, 0.0, -SHAFT_HEIGHT, yaw=0.0, ref=0x812)
        # Inner Door B: horizontal wall door (00245B8E) at (0, +2.0, SILL), yaw = -pi/2
        place(HORIZ_DOOR, 0.0, 2.0, SILL, yaw=-math.pi / 2, ref=0x813)
        # TransitionCellBound: 61389 tests chamber coordinates around (0, 0, 0) without subtracting
        # the marker position. Half-extents (1.4, 1.4, 2.0) cover z_chamber in [-2.0, +2.0]
        # (z_ship + [3.00, 7.00] in Marathon), excluding Marathon's floor at z_chamber = -5.00
        # while including both the elevated upper airlock deck (z_chamber = 0) and The Eye's deck.
        box = struct.pack("<7fI", 1.4, 1.4, 2.0, 0.8, 0.3, 0.2, 0.3, 1)
        place(BOUND, 0.0, 0.0, 0.0, ref=0x822, extra=[(b"XPRM", box)])

    children = b""
    if persistent:
        children += group(cell_id, 8, b"".join(persistent))
    if temporary:
        children += group(cell_id, 9, b"".join(temporary))
    return interior + group(cell_id, 6, children)


def build_vertical(out: Path = OUTPUT) -> bytes:
    blocks = [
        group(block, 2, group(sub, 3, vertical_cell(number)))
        for number in range(3)
        for block, sub in [((0x800 + number) % 10, ((0x800 + number) // 10) % 10)]
    ]
    groups = (
        pack_group(b"STAT", [closed_door()])
        + pack_group(b"DOOR", [vertical_hatch_door()])
        + pack_group(b"CELL", blocks)
    )
    rows = list(records(groups))
    entries = {form & 0xFFFFFF: values for _, form, values in rows if form is not None}
    if len(entries) != sum(form is not None for _, form, _ in rows):
        raise ValueError("Duplicate reference or cell ID")
    for side, base in enumerate((VERT_HATCH, HORIZ_DOOR)):
        outer, inner = entries[0x810 + side], entries[0x812 + side]
        if outer[b"NAME"] != inner[b"NAME"] or inner[b"NAME"] != struct.pack("<I", base) or b"XTEL" in inner:
            raise ValueError("Chamber doors must match exterior doors by base and start unlinked")
        target, flags, room = struct.unpack("<I24xII", outer[b"XTEL"])
        if (target, flags, room) != (LOCAL | (0x811 - side), 0, LOCAL | ROOM):
            raise ValueError("Wrong XTEL destination or transition room")
    data = pack_record(b"TES4", 0, VERSION, [
        (b"HEDR", struct.pack("<fII", 0.96, len(rows), max(entries) + 1)),
        (b"CNAM", b"OSF\0"),
        (b"MAST", b"Starfield.esm\0"),
        (b"BNAM", b"Main\0"),
        (b"INCC", bytes(4)),
    ], flags=1) + groups
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(data)
    return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", type=Path, default=OUTPUT)
    args = parser.parse_args()
    payload = build_vertical(args.out)
    print(f"Wrote {args.out} ({len(payload)} bytes)")
