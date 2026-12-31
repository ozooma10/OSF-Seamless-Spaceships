"""Build only the private ship survey variant. Local game data must stay on this PC."""

import argparse
import hashlib
import struct
import zlib
from pathlib import Path

from transition_room import DECK, OUTPUT, build
from pack_ships import read_records

SOURCE = rb"Architecture\City\Blockers\BKit_Floor04x04_01.nif"
MODEL = rb"OSFShipEdge\Floor.nif"
OUT = OUTPUT.parent / "ship-edge"
EDGE = 0.200  # metres into the doorway, within the existing +0.4 m walk


def read_floor(archive):
    """Read one model from the local 1.16.244 mesh patch, without extracting the archive."""
    target = b"meshes/" + SOURCE.lower().replace(b"\\", b"/")
    with archive.open("rb") as ba2:
        magic, version, kind, count, names = struct.unpack("<4sI4sIQ", ba2.read(24))
        if (magic, version, kind) != (b"BTDX", 2, b"GNRL"):
            raise ValueError("Unexpected mesh archive format")
        ba2.seek(names)
        for index in range(count):
            size, = struct.unpack("<H", ba2.read(2))
            if ba2.read(size).lower() == target:
                ba2.seek(32 + index * 36 + 16)
                offset, packed, size = struct.unpack("<QII", ba2.read(16))
                ba2.seek(offset)
                return zlib.decompress(ba2.read(packed)) if packed else ba2.read(size)
    raise ValueError("Stock floor missing from the mesh patch")


def inset_collision(model):
    # This exact NIF contains one axis-aligned hknpBoxShape. The TAG0 DATA
    # and ITEM tables locate its OBB, eight float3 vertices and six planes.
    if hashlib.sha256(model).hexdigest() != "76e1d3986f976f34f0ac4c3b14a51c8aa6ef197266fc4b2eac9a8fd449cb003f":
        raise ValueError("Unverified ship floor mesh")
    result = bytearray(model)

    def shift(offset, delta):
        value, = struct.unpack_from("<f", model, offset)
        struct.pack_into("<f", result, offset, value + delta)

    # Keep the far face, convex radius and top plane fixed. The OBB stores
    # each inner half extent in the W component of its corresponding axis.
    shift(1068, -EDGE / 2)  # Y half extent
    shift(1092, EDGE / 2)   # center Y
    for corner in (2, 3, 6, 7):
        shift(1104 + 12 * corner + 4, EDGE)
    shift(1260, EDGE)  # -Y plane constant
    return bytes(result)


def floor_fields(master):
    for _, form, _, fields in read_records(master, {b"STAT"}):
        if form == DECK:
            if dict(fields)[b"MODL"] != SOURCE + b"\0":
                raise ValueError("Unexpected stock floor model")
            replacements = {b"EDID": b"OSFShipEdgeFloor\0", b"MODL": MODEL + b"\0"}
            return [(key, replacements.get(key, value)) for key, value in fields]
    raise ValueError("Missing stock floor static")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", required=True, type=Path, help="Starfield Data folder")
    data = parser.parse_args().data
    model = inset_collision(read_floor(data / "Starfield - MeshesPatch.ba2"))
    plugin = build(docked=True, ship_floor=floor_fields(data / "Starfield.esm"))
    mesh = OUT / "Meshes" / MODEL.decode("ascii")
    mesh.parent.mkdir(parents=True, exist_ok=True)
    mesh.write_bytes(model)
    (OUT / "OSFDockedRoom.esm").write_bytes(plugin)
    print(f"Built {OUT} with the ship floor collision inset by {EDGE * 1000:g} mm")
