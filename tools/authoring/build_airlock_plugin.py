"""Builds assets/OSF Seamless Spaceships.esm, the optional plugin with the docked airlock.

The airlock is three rooms that look the same. Two of them wait in holding cells, and the mod moves them behind the docking doors of
the ship and the station. The third is the game's own kind of transition cell. When the player shuts a door behind them, the game
moves them from one room to the next without a loading screen.

It finds the doors on its own, by their base: the ship's outer door and the chamber's first door share one, the station's outer door
and the chamber's second door share another. That is why there are two different bases, and why the chamber's doors lead nowhere here.

All positions are relative to the outer door, with z = 0 on the deck. src/DockedAirlockPolicy.h has the same list, as the game forgets where
the parts of a holding cell were. tools/audit-hygiene.py compares the two and rebuilds this file to compare it as well.

    python tools/authoring/build_airlock_plugin.py    (needs Starfield.esm)
"""

import argparse
import math
import os
import struct
import sys
from collections.abc import Iterator
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "profiling"))
from pack_ships import fields, pack_group, pack_record, read_records  # noqa: E402

NAME = "OSF Seamless Spaceships.esm"
GAME_ROOT = Path(os.environ.get("XSE_SF_GAME_PATH", r"C:\Program Files (x86)\Steam\steamapps\common\Starfield"))

MASTER_AND_LIGHT = 0x101
HEADER_VERSION, FORM_VERSION = 0.96, 581
OWN = 0x01000000  # Starfield.esm is the only master.
FIRST_ID, LAST_ID = 0x800, 0xFFF  # What a light plugin can hold
PERSISTENT = 0x400

# Cells
SHIP_KIT, STATION_KIT, CHAMBER = 0x800, 0x801, 0x802
# Parts
FAR_LEAF, LINER, IMAGE_SPACE = 0x803, 0x804, 0x805
# References the mod looks up
SHIP_DOOR, STATION_DOOR, CHAMBER_SHIP_DOOR, CHAMBER_STATION_DOOR, BOUND = 0x810, 0x811, 0x812, 0x813, 0x822
SHIP_KIT_PARTS, STATION_KIT_PARTS, CHAMBER_PARTS = 0x830, 0x870, 0x8B0

# The game's own
DOOR_BASES = 0x0025ECD5, 0x00245B8E  # GenIntRmSmWallMid_DoorA00 and A01, which look the same
DOOR_MODEL = rb"Architecture\Generic\Animated\Doors\GenIntRmSmWallMid_DoorA00\GenIntRmSmWallMid_DoorA00.nif"
TRANSITION_BOUND = 0x0009C014
DECK = 0x0003A278  # BKit_Floor04x04_01, 4 x 4 m from its corner
WALL = 0x00052D3B  # GenIntParSmWallA_MidFull01, 4 m
LIGHT = 0x000E57BA  # LGT_ShipInterior_Omni_NS_Cool_001_1k
EFFECT_VOLUME = 0x00000043  # PostEffectVolume
NO_FOG = 0x00046F59  # ATM_Fog_None
FIXED_EXPOSURE, SPACE_VIEW = 0x0007CCC9, 0x0009A68A  # Image spaces
SPACE_REFLECTIONS = rb"Data\Textures\Cubemaps\Cell_SpaceCube.dds"

LENGTH = 4.0
SILL = -0.06  # The door's threshold goes under the deck.
WALL_X, WALL_Z = 0.85, -0.80  # Behind the liner, which has no collision
CEILING_Z = 3.25
LIGHT_Y, LIGHT_Z = (-1.24, 0.0, 1.24), 2.0  # Above the liner. They cast no shadows, and the player never walks through one.
EFFECT_Z, EFFECT_HALF_SIZE = 1.40, (1.65, 3.2, 1.9)
BOUND_HALF_SIZE = 0.7, 1.25, 2.0  # Around the chamber's origin, which is the only place the game looks.
ARRIVAL = 2.0, 0.1  # Past the other outer door and above its deck, for travel that skips the chamber

QUARTER = math.pi / 2


class Ref(NamedTuple):
    id: int
    base: int
    x: float
    y: float
    z: float
    yaw: float = 0.0
    extra: tuple[tuple[bytes, bytes], ...] = ()
    components: tuple[tuple[bytes, bytes], ...] = ()


def own(number: int) -> int:
    return OWN | number


def group(label: int, kind: int, body: bytes) -> bytes:
    return struct.pack("<4sIIIII", b"GRUP", 24 + len(body), label, kind, 0, 0) + body


def static(number: int, name: bytes, model: bytes, low: tuple, high: tuple) -> bytes:
    return pack_record(b"STAT", own(number), FORM_VERSION, [
        (b"EDID", name + b"\0"),
        (b"OBND", struct.pack("<6f", *low, *high)),
        (b"ODTY", bytes(4)),
        (b"BFCB", b"BGSKeywordForm_Component\0"),
        (b"BFCE", b""),
        (b"MODL", model + b"\0"),
        (b"FLLD", struct.pack("<I", 1)),
        (b"DNAM", struct.pack("<2f", 1, 1)),
    ])


def replaced(data: bytes, old: bytes, new: bytes) -> bytes:
    if data.count(old) != 1:
        raise ValueError(f"Starfield.esm has changed: {old[:40]!r} is there {data.count(old)} times")
    return data.replace(old, new)


def image_space(esm: Path) -> bytes:
    """A fixed exposure with the colors of the view from a ship in space, which is what both sides show while docked."""
    stock = {form: dict(items)[b"REFL"] for _, form, _, items in read_records(esm, {b"IMGS"}) if form in (FIXED_EXPOSURE, SPACE_VIEW)}
    data, space = stock[FIXED_EXPOSURE], stock[SPACE_VIEW]

    def text(value: bytes) -> bytes:
        return struct.pack("<H", len(value) + 1) + value + b"\0"

    def tone_mapping(source: bytes, start: bytes) -> bytes:
        if source.count(start) != 1:
            raise ValueError("Starfield.esm has changed: no tone mapping")
        return source[source.index(start):source.index(b"USER", source.index(start))]

    data = replaced(data, text(b"") + struct.pack("<f", 1) + text(b"DOF_FRONT_BACK"),
                    text(rb"Effects\LUTs\LGT_LUT_Space_curve.dds") + struct.pack("<f", 1) + text(b"DOF_FRONT_BACK"))
    data = replaced(data, tone_mapping(data, b"\0" + text(b"ACESReference")), tone_mapping(space, b"\1" + text(b"Hable")))
    # The settings are one chunk with its size in front.
    size_at = data.index(b"OBJT") + 4
    data = data[:size_at] + struct.pack("<I", data.index(b"USER") - size_at - 4) + data[size_at + 4:]
    return pack_record(b"IMGS", own(IMAGE_SPACE), FORM_VERSION, [(b"EDID", b"OSFAirlockImageSpace\0"), (b"REFL", data)])


def effect_volume(number: int, middle: float) -> Ref:
    """Gives all three rooms the same exposure, colors and reflections, and keeps out the fog of whatever is around them."""
    box = struct.pack("<II22f", 1, 5, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 1, 1, *EFFECT_HALF_SIZE)
    own_reflections = 1
    effect = struct.pack("<5I4fI3fI6fBf", 0, 0, own(IMAGE_SPACE), NO_FOG, 3, .5, 1, .2, 1, own_reflections, 1, 1, 1, 0, 1, 1, 1, 1, 1, 200, 0, .02)
    return Ref(number, EFFECT_VOLUME, 0, middle, EFFECT_Z, components=((b"BFCB", b"Volumes_Component\0"), (b"VLMS", box), (b"BFCE", b"")),
               extra=((b"XVL2", effect), (b"XVOI", struct.pack("<4f", 0, 0, 0, 1))))


def room(first: int, middle: float) -> list[Ref]:
    """What all three rooms have. The ship and the station bring their own deck."""
    half = LENGTH / 2
    return [
        Ref(first, own(LINER), 0, middle, 0),
        Ref(first + 1, WALL, -WALL_X, middle - half, WALL_Z, -QUARTER),
        Ref(first + 2, WALL, WALL_X, middle + half, WALL_Z, QUARTER),
        *(Ref(first + 3 + i, LIGHT, 0, middle + y, LIGHT_Z) for i, y in enumerate(LIGHT_Y)),
        effect_volume(first + 6, middle),
    ]


def kit(side: int) -> list[Ref]:
    """The room behind one of the docking doors: from its outer door to what looks like the chamber's far door."""
    door, parts, along = (SHIP_DOOR, SHIP_KIT_PARTS, 1) if side == 0 else (STATION_DOOR, STATION_KIT_PARTS, -1)
    # To the other outer door, past the chamber. Whoever comes out of it goes on in the same direction.
    beyond, above = ARRIVAL
    teleport = struct.pack("<I6fII", own(STATION_DOOR if side == 0 else SHIP_DOOR), 0, along * beyond, above, 0, 0, side * math.pi,
                           0, own(CHAMBER))
    return [
        Ref(door, DOOR_BASES[side], 0, 0, SILL, along * QUARTER, extra=((b"XTEL", teleport),)),
        *room(parts, along * LENGTH / 2),
        Ref(parts + 7, own(FAR_LEAF), 0, along * LENGTH, SILL, -along * QUARTER),
    ]


def chamber() -> tuple[list[Ref], list[Ref]]:
    """What the mod looks up, and the rest."""
    half = LENGTH / 2
    bound = struct.pack("<7fI", *BOUND_HALF_SIZE, 0.8, 0.3, 0.2, 0.3, 1)
    found = [
        Ref(CHAMBER_SHIP_DOOR, DOOR_BASES[0], 0, -half, SILL, QUARTER),
        Ref(CHAMBER_STATION_DOOR, DOOR_BASES[1], 0, half, SILL, -QUARTER),
        Ref(BOUND, TRANSITION_BOUND, 0, 0, 0, extra=((b"XPRM", bound),)),
    ]
    return found, [
        *room(CHAMBER_PARTS, 0),
        Ref(CHAMBER_PARTS + 7, DECK, -half, -half, 0),
        Ref(CHAMBER_PARTS + 8, DECK, -half, -half, CEILING_Z),
    ]


def cell(number: int, name: bytes, persistent: list[Ref], temporary: list[Ref]) -> bytes:
    record = pack_record(b"CELL", own(number), FORM_VERSION, [
        (b"EDID", name + b"\0"),
        (b"DATA", struct.pack("<I", 1)),  # An interior
        (b"XCLL", struct.pack("<28xf24xI48x", 1.0, 0xA1000)),  # No ambient light
        (b"LTMP", bytes(4)),
        (b"XCLW", struct.pack("<I", 0x7F7FFFFF)),  # No water
        (b"XILS", struct.pack("<f", 1)),
        (b"XCIM", struct.pack("<I", own(IMAGE_SPACE))),
        (b"XEMP", SPACE_REFLECTIONS + b"\0"),
    ])

    def pack(refs: list[Ref], flags: int) -> bytes:
        return b"".join(pack_record(b"REFR", own(ref.id), FORM_VERSION, [
            *ref.components, (b"NAME", struct.pack("<I", ref.base)), *ref.extra,
            (b"DATA", struct.pack("<6f", ref.x, ref.y, ref.z, 0, 0, ref.yaw)),
        ], flags) for ref in refs)

    children = group(own(number), 8, pack(persistent, PERSISTENT))
    if temporary:
        children += group(own(number), 9, pack(temporary, 0))
    return group(number % 10, 2, group(number // 10 % 10, 3, record + group(own(number), 6, children)))


def walk(data: bytes, start: int = 0, end: int | None = None) -> Iterator[tuple[bytes, int, int, dict[bytes, bytes]]]:
    """Every record and group, with the flags and fields of a record."""
    end = len(data) if end is None else end
    while start < end:
        kind, size, flags, form = struct.unpack_from("<4sIII", data, start)
        stop = start + size + (0 if kind == b"GRUP" else 24)
        if not start + 24 <= stop <= end:
            raise ValueError(f"{kind!r} at {start} does not fit")
        if kind == b"GRUP":
            yield kind, 0, 0, {}
            yield from walk(data, start + 24, stop)
        else:
            yield kind, form, flags, dict(fields(data[start + 24:stop]))
        start = stop


def check(groups: bytes) -> tuple[int, int]:
    """Returns how many records and groups there are, and the highest ID. The game takes a wrong ID without a word."""
    rows = list(walk(groups))
    records = {form: (kind, flags, values) for kind, form, flags, values in rows if kind != b"GRUP"}
    if len(records) != sum(kind != b"GRUP" for kind, *_ in rows):
        raise ValueError("An ID is there twice")
    if outside := [hex(form) for form in records if not own(FIRST_ID) <= form <= own(LAST_ID)]:
        raise ValueError(f"Not an ID of a light plugin: {outside}")

    for form, (kind, _, values) in records.items():
        if kind == b"REFR" and (base := struct.unpack("<I", values[b"NAME"])[0]) >= OWN and records.get(base, b"?")[0] != b"STAT":
            raise ValueError(f"{form:08X} has no base")
    for side, (outer, inner) in enumerate(((SHIP_DOOR, CHAMBER_SHIP_DOOR), (STATION_DOOR, CHAMBER_STATION_DOOR))):
        outer, inner = records[own(outer)][2], records[own(inner)][2]
        if outer[b"NAME"] != inner[b"NAME"] or b"XTEL" in inner:
            raise ValueError("The game cannot match the chamber's doors")
        target, flags, through = struct.unpack("<I24xII", outer[b"XTEL"])
        if (target, flags, through) != (own((STATION_DOOR, SHIP_DOOR)[side]), 0, own(CHAMBER)):
            raise ValueError("An outer door leads to the wrong place")
    return len(rows), max(records) & 0xFFF


def build(esm: Path) -> bytes:
    """The same bytes every time."""
    groups = pack_group(b"IMGS", [image_space(esm)])
    groups += pack_group(b"STAT", [
        static(FAR_LEAF, b"OSFAirlockFarDoor", DOOR_MODEL, (-.08, -1.08, -.08), (.08, 1.08, 2.68)),
        static(LINER, b"OSFAirlockLiner", rb"OSFSeamlessSpaceships\AirlockLiner.nif", (-1.02, -1.968, -.06), (1.02, 1.968, 2.27)),
    ])
    groups += pack_group(b"CELL", [
        cell(SHIP_KIT, b"OSFAirlockShipHolding", kit(0), []),
        cell(STATION_KIT, b"OSFAirlockStationHolding", kit(1), []),
        cell(CHAMBER, b"OSFAirlockChamber", *chamber()),
    ])
    count, last = check(groups)
    return pack_record(b"TES4", 0, FORM_VERSION, [
        (b"HEDR", struct.pack("<fII", HEADER_VERSION, count, last + 1)),
        (b"CNAM", b"ozooma10\0"),
        (b"MAST", b"Starfield.esm\0"),
        (b"BNAM", b"Main\0"),
        (b"INCC", struct.pack("<I", 3)),  # Interior cells
    ], MASTER_AND_LIGHT) + groups


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--esm", type=Path, default=GAME_ROOT / "Data" / "Starfield.esm", help="path to Starfield.esm")
    data = build(parser.parse_args().esm)
    path = ROOT / "assets" / NAME
    path.write_bytes(data)
    print(f"{path.name}: {len(data)} bytes")


if __name__ == "__main__":
    main()
