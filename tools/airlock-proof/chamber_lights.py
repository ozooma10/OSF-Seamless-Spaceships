"""Build a local override of just the three Flush chamber light references."""

import hashlib
import struct

from transition_room import LOCAL, OUTPUT, ROOM, VERSION, group, records
from pack_ships import pack_group, pack_record

FOLDER = OUTPUT.parent / "ship-edge" / "Flush"
MASTER = "OSFDockedRoom.esm"
PATCH = "OSFChamberLights.esm"
FLUSH = "397761C3BE427357B4B0A12BA45199EDF584E37C36E104DE4514FB33AA01C746"
LIGHTS = (LOCAL | 0x8B4, LOCAL | 0x8B5, LOCAL | 0x8B6)


def build_override(source):
    # Starfield and the full-sized fixture are masters 00 and 01, so the
    # chamber and overridden references retain their serialized form IDs.
    if hashlib.sha256(source).hexdigest().upper() != FLUSH:
        raise ValueError("expected the private Flush master")
    rows = {form: items for _, form, items in records(source) if form is not None}
    room = LOCAL | ROOM
    cell = pack_record(b"CELL", room, VERSION, list(rows[room].items()))
    lights = []
    for form in LIGHTS:
        items = rows[form].copy()
        items[b"NAME"] = rows[LOCAL | 0x835][b"NAME"]  # same 1k base as both endpoints
        lights.append(pack_record(b"REFR", form, VERSION, list(items.items())))
    children = group(room, 6, group(room, 9, b"".join(lights)))
    block = group(ROOM % 10, 2, group(ROOM // 10 % 10, 3, cell + children))
    groups = pack_group(b"CELL", [block])
    header = pack_record(b"TES4", 0, VERSION, [
        (b"HEDR", struct.pack("<fII", .96, len(list(records(groups))), 0x800)),
        (b"CNAM", b"OSF\0"),
        (b"MAST", b"Starfield.esm\0"),
        (b"MAST", MASTER.encode() + b"\0"),
        (b"ONAM", struct.pack("<3I", *LIGHTS)),
        (b"BNAM", b"Main\0"),
        (b"INCC", bytes(4)),
    ], flags=1)
    return header + groups


if __name__ == "__main__":
    target = FOLDER / PATCH
    target.write_bytes(build_override((FOLDER / MASTER).read_bytes()))
    print(f"Built {target} ({hashlib.sha256(target.read_bytes()).hexdigest().upper()})")
