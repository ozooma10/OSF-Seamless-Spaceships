"""Writes a private plugin with a landed ship as large as the ship builder allows: 130 modules within 80 x 80 x 40 m.

It is a copy of the game's own DebugMaxLandable with a walk-in bay. Its frame of empty modules gives way to more decks of habs. A vanilla ship list then leads to the copy, so the console can place it. The output holds data of the game and
must not be shared.
"""

import argparse
import json
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))
from pack_ships import FIRST_ID, PART, pack_group, pack_record, read_records  # noqa: E402

NAME = "OSFBigShip.esm"
MAX_MODULES, MAX_SIZE = 130, (80, 80, 40)  # uSpaceshipBuilderMaxModules, fSpaceshipBuilderMaxSize
SHIP, SHIP_LIST = 0x09C21C, 0x055FBF
LADDER_BAY, WALK_IN_BAY, COMPANIONWAY = 0x22D10E, 0x21CE53, 0x083068
FRAME = {0x227DC5, 0x21F54C, 0x233186, 0x22D126}  # risers, spines, braces and hulls
CONNECTION = {(-32.0, 28.53, z) for z in (-7.56, -4.06, -0.56)}  # risers from the lowest deck to the new ones
DECKS = (2.94, 6.44, 9.94)
CARGO, TOP_DECK = 0x0830F5, 13.44  # the largest hab, for the modules left
# One deck, as the ship already has it, with the control room in place of the way down to the bay
DECK = [
    (0x083134, -32, -19.47), (0x083134, -32, 4.53), (0x0830F5, 8, -19.47), (0x0830F5, -16, -19.47), (0x0830F5, 8, 4.53),
    (0x0830F5, -16, 4.53), (0x011B84, 24, -19.47), (0x011B84, 24, 4.53), (0x2D1A46, 16, 24.53), (0x2BDD89, -12, 24.53),
    (0x011AF6, -24, 24.53), (0x036120, -32, 24.53), (0x084D42, 0, 24.53),
]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True, help="the game's Data folder")
    parser.add_argument("--out", type=Path, required=True)
    options = parser.parse_args()

    names, ship, ship_list = {}, None, None
    for kind, form_id, version, items in read_records(options.data / "Starfield.esm", {b"GBFM", b"LVLB"}):
        if kind == b"GBFM" and items[0][0] == b"EDID":
            names[form_id] = items[0][1].rstrip(b"\0").decode()
        if form_id == SHIP:
            ship = version, items
        elif form_id == SHIP_LIST:
            ship_list = version, items
    if not ship or not ship_list:
        raise SystemExit("The game's ship or ship list is missing.")

    version, items = ship
    start = next(at for at, (kind, _) in enumerate(items) if kind == b"BUO4")
    parts = [list(struct.unpack_from("<II3f3fI", items[start][1], at)) for at in range(0, len(items[start][1]), PART)]
    # After the modules come their number and the three fields with the colors of each.
    colors = [items[start + 2 + 3 * at:start + 5 + 3 * at] for at in range(len(parts))]
    rest = items[start + 2 + 3 * len(parts):]
    if items[start + 1] != (b"BODM", struct.pack("<I", len(parts))) or \
            any([kind for kind, _ in group] != [b"BODC", b"BODS", b"BODV"] for group in colors) or \
            any(kind in {b"BODC", b"BODS", b"BODV"} for kind, _ in rest):
        raise SystemExit("The ship's modules are not laid out as expected.")

    def is_spare(part: list) -> bool:
        x, y, z = (round(value, 2) for value in part[2:5])
        return part[0] in FRAME and z > -11 and (x, y, z) not in CONNECTION

    spare = [part for part in parts if is_spare(part)]
    bay = next(part for part in parts if part[0] == LADDER_BAY)
    bay[0], bay[2:5] = WALK_IN_BAY, (0.0, 28.53, -14.56)
    kept = len(parts) - len(spare)
    habs = [(COMPANIONWAY, 0, 20.53, -14.56)] + [(hab, x, y, z) for z in DECKS for hab, x, y in DECK]
    habs += [(hab, x, y, TOP_DECK) for hab, x, y in DECK if hab == CARGO]
    if kept + len(habs) != MAX_MODULES or len(habs) > len(spare):
        raise SystemExit(f"Not {MAX_MODULES} modules: {kept} and {len(habs)}.")
    for part, (hab, *place) in zip(spare, habs):
        part[0], part[2:5], part[5:8] = hab, place, (0.0, 0.0, 0.0)
    dropped = {id(part) for part in spare[len(habs):]}
    chosen = [(part, group) for part, group in zip(parts, colors) if id(part) not in dropped]
    parts = [part for part, _ in chosen]

    def get_size(part: list) -> tuple[int, int]:
        found = re.search(r"_(\d)L(\d)W\dH", names[part[0]])
        return (8 * int(found[2]), 8 * int(found[1])) if found else (8, 8)

    size = []
    for axis in range(3):
        half = [get_size(part)[axis] / 2 if axis < 2 else 1.75 for part in parts]
        size.append(round(max(p[2 + axis] + h for p, h in zip(parts, half)) - min(p[2 + axis] - h for p, h in zip(parts, half)), 1))
    if any(length > limit for length, limit in zip(size, MAX_SIZE)):
        raise SystemExit(f"Too large: {size}.")

    form_id = 1 << 24 | FIRST_ID
    items = [
        (b"EDID", b"OSFBigShip\0"), *items[1:start],
        (b"BUO4", b"".join(struct.pack("<II3f3fI", *part) for part in parts)),
        (b"BODM", struct.pack("<I", len(parts))), *(field for _, group in chosen for field in group), *rest,
    ]
    list_items = [(kind, value[:4] + struct.pack("<I", form_id) + value[8:] if kind == b"LVLO" else value) for kind, value in ship_list[1]]
    header = [
        (b"HEDR", struct.pack("<fII", 0.96, 4, FIRST_ID + 1)), (b"CNAM", b"OSF\0"), (b"MAST", b"Starfield.esm\0"),
        (b"BNAM", b"Main\0"), (b"INCC", bytes(4)),
    ]
    options.out.mkdir(parents=True, exist_ok=True)
    (options.out / NAME).write_bytes(
        pack_record(b"TES4", 0, version, header, flags=1) + pack_group(b"GBFM", [pack_record(b"GBFM", form_id, version, items)]) +
        pack_group(b"LVLB", [pack_record(b"LVLB", SHIP_LIST, ship_list[0], list_items)]))
    print(json.dumps({
        "plugin": NAME, "list": f"{SHIP_LIST:08X}", "base": f"{form_id & 0xFFFFFF:06X}", "modules": len(parts),
        "habs": sum("_Hab_" in names[part[0]] for part in parts), "meters": size,
    }))


if __name__ == "__main__":
    main()
