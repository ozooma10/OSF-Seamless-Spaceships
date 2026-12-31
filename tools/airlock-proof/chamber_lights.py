"""Build one local Flush control for the chamber lights, cubemap or fixed exposure."""

import argparse
import hashlib
import struct

from transition_room import LOCAL, OUTPUT, ROOM, VERSION, group, records
from pack_ships import pack_group, pack_record

FOLDER = OUTPUT.parent / "ship-edge" / "Flush"
MASTER = "OSFDockedRoom.esm"
PATCH = "OSFChamberLights.esm"
CUBEMAP_PATCH = "OSFChamberCubemap.esm"
EXPOSURE_PATCH = "OSFChamberEV2.esm"
# Stock XEMP from MenuLightGen (00092C81). The Den has no explicit XEMP.
SHIP_CUBEMAP = b"data\\Textures\\Cubemaps\\Cell_ShipInteriorCube.dds\0"
FLUSH = "397761C3BE427357B4B0A12BA45199EDF584E37C36E104DE4514FB33AA01C746"
LIGHTS = (LOCAL | 0x8B4, LOCAL | 0x8B5, LOCAL | 0x8B6)
VOLUME = LOCAL | 0x8B7
EV2 = struct.pack("<I", 0x0003605E)  # LGT_LUT_Int_NoLut_Ev2


def build_override(source, *, ship_cubemap=False, exposure_ev2=False):
    # Starfield and the full-sized fixture are masters 00 and 01, so the
    # chamber and overridden references retain their serialized form IDs.
    if hashlib.sha256(source).hexdigest().upper() != FLUSH:
        raise ValueError("expected the private Flush master")
    if ship_cubemap and exposure_ev2:
        raise ValueError("choose only one lighting control")
    rows = {form: items for _, form, items in records(source) if form is not None}
    room = LOCAL | ROOM
    refs = {}
    if ship_cubemap:
        rows[room][b"XEMP"] = SHIP_CUBEMAP
    elif exposure_ev2:
        # The chamber and its post-effect volume both select the same
        # fixed exposure. Leave the two endpoint volumes on EV4.
        rows[room][b"XCIM"] = EV2
        volume = rows[VOLUME]
        effect = volume[b"XVL2"]
        volume[b"XVL2"] = effect[:8] + EV2 + effect[12:]
        refs[VOLUME] = volume
    else:
        for form in LIGHTS:
            items = rows[form]
            items[b"NAME"] = rows[LOCAL | 0x835][b"NAME"]  # same 1k base as both endpoints
            refs[form] = items
    children = b""
    overrides = []
    if refs:
        body = b"".join(pack_record(b"REFR", form, VERSION, list(items.items())) for form, items in refs.items())
        children = group(room, 6, group(room, 9, body))
        overrides.append((b"ONAM", struct.pack(f"<{len(refs)}I", *refs)))
    cell = pack_record(b"CELL", room, VERSION, list(rows[room].items()))
    block = group(ROOM % 10, 2, group(ROOM // 10 % 10, 3, cell + children))
    groups = pack_group(b"CELL", [block])
    header = pack_record(b"TES4", 0, VERSION, [
        (b"HEDR", struct.pack("<fII", .96, len(list(records(groups))), 0x800)),
        (b"CNAM", b"OSF\0"),
        (b"MAST", b"Starfield.esm\0"),
        (b"MAST", MASTER.encode() + b"\0"),
        *overrides,
        (b"BNAM", b"Main\0"),
        (b"INCC", bytes(4)),
    ], flags=1)
    return header + groups


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    control = parser.add_mutually_exclusive_group()
    control.add_argument("--ship-cubemap", action="store_true", help="Change only XEMP. Keep the original 5k lights.")
    control.add_argument("--exposure-ev2", action="store_true", help="Change only the chamber's fixed EV4 to EV2.")
    args = parser.parse_args()
    target = FOLDER / (EXPOSURE_PATCH if args.exposure_ev2 else CUBEMAP_PATCH if args.ship_cubemap else PATCH)
    target.write_bytes(build_override((FOLDER / MASTER).read_bytes(), **vars(args)))
    print(f"Built {target} ({hashlib.sha256(target.read_bytes()).hexdigest().upper()})")
