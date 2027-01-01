"""Build only the private ship survey variant. Local game data must stay on this PC."""

import argparse
import hashlib
import math
import struct
import zlib
from pathlib import Path

from transition_room import DECK, OUTPUT, build
from pack_ships import read_records

SOURCE = rb"Architecture\City\Blockers\BKit_Floor04x04_01.nif"
MODEL = rb"OSFShipEdge\Floor.nif"
OUT = OUTPUT.parent / "ship-edge"
STOCK_SHA256 = "76e1d3986f976f34f0ac4c3b14a51c8aa6ef197266fc4b2eac9a8fd449cb003f"
# Near face in metres along the unmodified walk. Zero uses the stock face.
EDGES = {
    "Inset": 0.200,
    "Extended": -0.250,
    "BothInset": 0.200,
    "Matched": 0.200,
    "Flush": 0.0,
    "Sloped": 0.0,
    "TrueDeck": 0.0,
}
# All 11 stock drops in 20261231-052713-123, relative to the approach (metres).
STOCK_TOP = -0.932172656059265 - (-0.9269000291824341)
# Sloped variant: 0.81 m entry ramp (-5.273 -> 0 mm) overlapping a 0 mm plateau.
RAMP_LENGTH = 0.810
PLATEAU_START = 0.790
_BOX_SIGNS = (
    (1, 1, 1),
    (-1, 1, 1),
    (1, -1, 1),
    (-1, -1, 1),
    (1, 1, -1),
    (-1, 1, -1),
    (1, -1, -1),
    (-1, -1, -1),
)
_SHAPE_ITEM_OFFSETS = (48, 60, 68, 76, 84, 92, 100, 584, 608)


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


def shape_floor(model, edge, *, match_stock=False):
    # This exact NIF contains one axis-aligned hknpBoxShape. The TAG0 DATA
    # and ITEM tables locate its OBB, eight float3 vertices and six planes.
    if hashlib.sha256(model).hexdigest() != STOCK_SHA256:
        raise ValueError("Unverified ship floor mesh")
    result = bytearray(model)

    def shift(offset, delta):
        value, = struct.unpack_from("<f", model, offset)
        struct.pack_into("<f", result, offset, value + delta)

    # The OBB stores each inner half extent in the W component of its axis.
    shift(1068, -edge / 2)  # Y half extent
    shift(1092, edge / 2)   # center Y
    for corner in (2, 3, 6, 7):
        shift(1104 + 12 * corner + 4, edge)
    shift(1260, edge)  # -Y plane constant
    if match_stock:
        # The walking surface includes the convex radius. Move only the top
        # face of the shared box, keeping the underside and visual mesh fixed.
        radius, = struct.unpack_from("<f", model, 960)
        inner_top, = struct.unpack_from("<f", model, 1112)
        delta = STOCK_TOP - (inner_top + radius)
        shift(1084, delta / 2)  # Z half extent
        shift(1096, delta / 2)  # center Z
        for corner in range(4):
            shift(1104 + 12 * corner + 8, delta)
        shift(1276, -delta)  # +Z plane constant
    return bytes(result)


def _pack_tag0_chunk(tag, flags, payload):
    return struct.pack(">I", (flags << 30) | (len(payload) + 8)) + tag + payload


def _write_box_shape(shape_block, axes, half, center, center_w, *, max_penetration=None):
    col0, col1, col2 = axes
    hx, hy, hz = half
    cx, cy, cz = center
    struct.pack_into(
        "<16f",
        shape_block,
        112,
        col0[0], col0[1], col0[2], hx,
        col1[0], col1[1], col1[2], hy,
        col2[0], col2[1], col2[2], hz,
        cx, cy, cz, center_w,
    )
    for index, (sx, sy, sz) in enumerate(_BOX_SIGNS):
        vx = cx + sx * hx * col0[0] + sy * hy * col1[0] + sz * hz * col2[0]
        vy = cy + sx * hx * col0[1] + sy * hy * col1[1] + sz * hz * col2[1]
        vz = cz + sx * hx * col0[2] + sy * hy * col1[2] + sz * hz * col2[2]
        struct.pack_into("<3f", shape_block, 176 + 12 * index, vx, vy, vz)
    planes = (
        (col0, hx),
        ((-col0[0], -col0[1], -col0[2]), hx),
        (col1, hy),
        ((-col1[0], -col1[1], -col1[2]), hy),
        (col2, hz),
        ((-col2[0], -col2[1], -col2[2]), hz),
    )
    for index, (normal, extent) in enumerate(planes):
        dist = -(normal[0] * cx + normal[1] * cy + normal[2] * cz + extent)
        struct.pack_into("<4f", shape_block, 272 + 16 * index, normal[0], normal[1], normal[2], dist)
    if max_penetration is not None:
        half16 = struct.unpack("<I", struct.pack("<f", max_penetration))[0] >> 16
        struct.pack_into("<H", shape_block, 56, half16)


def shape_sloped_floor(model):
    """Split the stock floor collision into two static hknpBoxShape bodies.

    Body 0 is a gentle entry ramp starting flush with Silent Runner's stock
    deck (STOCK_TOP at y = 0) and climbing to 0 mm by y = 0.801 m. Body 1 is
    a level 0 mm plateau from y = 0.790 m to the far edge so all four native
    transfers share the exact 0 mm datum while the visual BSGeometry stays
    untouched.
    """
    if hashlib.sha256(model).hexdigest() != STOCK_SHA256:
        raise ValueError("Unverified ship floor mesh")
    if (
        model[516:520] != b"TAG0"
        or struct.unpack_from("<I", model, 230)[0] != 6172
        or struct.unpack_from("<I", model, 508)[0] != 6168
    ):
        raise ValueError("Unexpected TAG0 framing in stock floor mesh")

    data_payload = model[544:1616]
    radius, = struct.unpack_from("<f", model, 960)
    hx, = struct.unpack_from("<f", model, 1052)
    hy, = struct.unpack_from("<f", model, 1068)
    hz, = struct.unpack_from("<f", model, 1084)
    cx, cy, cz, center_w = struct.unpack_from("<4f", model, 1088)
    y_max = cy + hy + radius
    stock_top = cz + hz + radius

    # Body 0: tilted ramp spanning outer length RAMP_LENGTH along col1.
    # Place the near top-face inner vertex at y = radius so the front convex
    # hull edge starts at y = 0 without protruding into the ship passage.
    ramp_hy = RAMP_LENGTH / 2.0 - radius
    sin_t = (stock_top - STOCK_TOP) / (2.0 * ramp_hy)
    cos_t = math.sqrt(1.0 - sin_t * sin_t)
    ramp_axes = ((1.0, 0.0, 0.0), (0.0, cos_t, sin_t), (0.0, -sin_t, cos_t))
    y_near = radius * (1.0 - sin_t)
    mid_y = y_near + ramp_hy * cos_t
    mid_z = (STOCK_TOP + stock_top) / 2.0
    ramp_center = (
        cx,
        mid_y - (hz + radius) * ramp_axes[2][1],
        mid_z - (hz + radius) * ramp_axes[2][2],
    )
    shape0 = bytearray(data_payload[384:1072])
    _write_box_shape(
        shape0,
        ramp_axes,
        (hx, ramp_hy, hz),
        ramp_center,
        center_w,
        max_penetration=0.165 * RAMP_LENGTH,
    )

    # Body 1: axis-aligned plateau at 0 mm overlapping the ramp join.
    plat_cy = (PLATEAU_START + y_max) / 2.0
    plat_hy = (y_max - PLATEAU_START) / 2.0 - radius
    shape1 = bytearray(data_payload[384:1072])
    _write_box_shape(
        shape1,
        ((1.0, 0.0, 0.0), (0.0, 1.0, 0.0), (0.0, 0.0, 1.0)),
        (hx, plat_hy, hz),
        (cx, plat_cy, cz),
        center_w,
    )
    for rel, expected in zip(_SHAPE_ITEM_OFFSETS, range(5, 14)):
        current, = struct.unpack_from("<I", shape1, rel)
        if current != expected:
            raise ValueError(f"Unexpected shape item index {current} at +{rel}")
        struct.pack_into("<I", shape1, rel, expected + 10)

    body0 = bytearray(data_payload[192:384])
    body1 = bytearray(data_payload[192:384])
    struct.pack_into("<I", body1, 0, 14)
    new_data = bytes(data_payload[0:192]) + bytes(body0) + bytes(body1) + bytes(shape0) + bytes(shape1)

    stock_items = list(struct.iter_unpack("<III", model[6368:6536]))
    if len(stock_items) != 14:
        raise ValueError("Unexpected stock ITEM count")
    new_items = [
        stock_items[0],
        stock_items[1],
        stock_items[2],
        (stock_items[3][0], stock_items[3][1], 2),
        *((tf, off + 192, cnt) for tf, off, cnt in stock_items[4:]),
        *((tf, off + 880, cnt) for tf, off, cnt in stock_items[4:]),
    ]
    new_item_bytes = b"".join(struct.pack("<III", *row) for row in new_items)

    pos = 6544
    new_ptch = bytearray()
    while pos < 6680:
        type_idx, count = struct.unpack_from("<II", model, pos)
        pos += 8
        offsets = list(struct.unpack_from(f"<{count}I", model, pos))
        pos += 4 * count
        if all(off < 192 for off in offsets):
            expanded = offsets
        elif offsets == [192]:
            expanded = [192, 384]
        elif all(off >= 384 for off in offsets):
            expanded = [off + 192 for off in offsets] + [off + 880 for off in offsets]
        else:
            raise ValueError(f"Unexpected PTCH offsets {offsets} for type {type_idx}")
        new_ptch += struct.pack(f"<II{len(expanded)}I", type_idx, len(expanded), *expanded)

    data_chunk = _pack_tag0_chunk(b"DATA", 1, new_data)
    item_chunk = _pack_tag0_chunk(b"ITEM", 1, new_item_bytes)
    ptch_chunk = _pack_tag0_chunk(b"PTCH", 1, bytes(new_ptch))
    indx_chunk = _pack_tag0_chunk(b"INDX", 0, item_chunk + ptch_chunk)
    tag0_chunk = _pack_tag0_chunk(b"TAG0", 0, model[520:536] + data_chunk + model[1616:6352] + indx_chunk)

    prefix = bytearray(model[:512])
    struct.pack_into("<I", prefix, 230, len(tag0_chunk) + 4)
    struct.pack_into("<I", prefix, 508, len(tag0_chunk))
    return bytes(prefix) + tag0_chunk + model[6680:]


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
    parser.add_argument("--edge", choices=EDGES, required=True)
    args = parser.parse_args()
    # Both height-matched surveys, the sloped variant and true-deck share the floor static.
    match_stock = args.edge in ("Matched", "Flush")
    both = match_stock or args.edge in ("BothInset", "Sloped", "TrueDeck")
    edge = EDGES[args.edge]
    stock = read_floor(args.data / "Starfield - MeshesPatch.ba2")
    model = shape_sloped_floor(stock) if args.edge == "Sloped" else shape_floor(stock, edge, match_stock=match_stock)
    plugin = build(docked=True, ship_floor=floor_fields(args.data / "Starfield.esm"), inset_chamber=both)
    folder = OUT / args.edge
    mesh = folder / "Meshes" / MODEL.decode("ascii")
    mesh.parent.mkdir(parents=True, exist_ok=True)
    mesh.write_bytes(model)
    (folder / "OSFDockedRoom.esm").write_bytes(plugin)
    print(f"Built {folder} with ship floor collision starting at local Y {edge * 1000:+g} mm")
