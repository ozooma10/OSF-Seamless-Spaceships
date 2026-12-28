"""Builds what an open ladder hatch needs besides the game's own models. src/EngineHatchParts.cpp puts it into the inside hatch.

- HatchLadder replaces LadderMesh:0 of ShipFloorLoadHatch. That one has to be hidden, because it also holds a black plate across
  the shaft: the inner rails, three rungs, both ring frames and two wall panels would go with it.
- HatchLadderTop is two more rungs. It rests inside the ladder and comes up with the lid, as the rungs of the game's own
  ladders end 1.75 m above the floor and those of the hatch at 1.25 m.
- HatchShaft<height in cm> closes the shaft between the two hatches, one for each height the game's landing bays have.

All sizes are in metres in the space of the inside hatch: the floor is at z = 0 and the ladder at +y. They follow the hatch, so
its decals and lamps still sit on the surfaces. Nothing here is copied: the materials and the cloth panels are used by name, from
the player's own game files.

    python tools/authoring/build_hatch_parts.py    (needs numpy)
"""
import hashlib
import math
import shutil
import struct
import zlib
from itertools import product
from pathlib import Path

import numpy as np

ASSETS = Path(__file__).resolve().parents[2] / "assets"
FOLDER = "OSFSeamlessSpaceships"

PLASTIC = rb"Materials\Ships\Interior\Nova\ShipPlasticShinyGray01.mat"
CLOTH = rb"Materials\Ships\Discovery\ShipClothPanel01.mat"
CLOTH_MESH = rb"e13112fa3289f765343c\fb34976ce05e2b7e3d56", 4197, 810  # Name, indices and vertices, as in the hatch.
CLOTH_BOUNDS = (0.001, 0.0, 0.203), (0.776, 0.774, 0.175)
CLOTH_LOCAL_Z = -0.4775  # Where the hatch has it, from z = -0.45 to -0.10.

SIZE = 2.0  # The corners are kept in 16 bits, up to this far from the middle.
TEXTURE_PER_METRE = 0.6

BOTTOM = -0.5  # Of the inside hatch.
OUTSIDE_LADDER_TOP, OUTSIDE_WALL_TOP, OUTSIDE_LAST_RUNG = 2.891, 2.929, 2.883  # Above the foot of the outside hatch.
OUTSIDE_LID = 2.889, 2.929
# Nova NG-6, both Deimos 120LD and Hope 4, each with how far the lid outside rises before it slides, as in FindShaftModel.
SHAFTS = {3.50: 0.0, 3.55: 0.0, 4.05: 0.267}
RUNG_SPACING = 0.25
TOP_RISE = 0.5  # kLadderTopRiseMeters in EngineHatchParts.cpp

RAIL_Y = 0.6652, 0.7339
INNER_RAIL = 0.2767, 0.3049
OUTER_RAILS = (0.340, 0.391), (0.448, 0.476)
RUNG_Y = 0.680, 0.7204
RUNG_HALF_HEIGHT = 0.01765
BEVEL = 0.0045

# A quarter of a round corner, as the hatch has them.
CORNER = (1, 0), (0.958, 0.212), (0.877, 0.407), (0.757, 0.586), (0.586, 0.757), (0.407, 0.877), (0.212, 0.958), (0, 1)
OPENING, FLANGE = 0.739, 0.941  # Half the width of the hole, and of the frames around it.


class Mesh:
    """Convex faces, collected into groups that the game draws and culls as one."""

    MAX_VERTICES, MAX_TRIANGLES = 96, 126

    def __init__(self):
        self.groups = [([], [])]

    def face(self, points, normals, along):
        """A flat face. Its texture runs in the direction along."""
        points, normals = np.asarray(points, float), np.asarray(normals, float)
        flat = normals.mean(axis=0)
        flat /= np.linalg.norm(flat)
        facing = sum(np.cross(points[i] - points[0], points[i + 1] - points[0]) for i in range(1, len(points) - 1))
        if np.dot(facing, flat) < 0:
            points, normals = points[::-1], normals[::-1]
        along = np.asarray(along, float) - flat * np.dot(along, flat)
        along /= np.linalg.norm(along)
        across = np.cross(flat, along)
        corners = [(tuple(p), tuple(n / np.linalg.norm(n)), (np.dot(p, along) * TEXTURE_PER_METRE, np.dot(p, across) * TEXTURE_PER_METRE),
                    tuple(along)) for p, n in zip(points, normals)]
        vertices, triangles = self.groups[-1]
        if len(vertices) + len(corners) > self.MAX_VERTICES or len(triangles) + len(corners) - 2 > self.MAX_TRIANGLES:
            self.groups.append(([], []))
            vertices, triangles = self.groups[-1]
        first = len(vertices)
        vertices += corners
        triangles += [(first, first + i, first + i + 1) for i in range(1, len(corners) - 1)]

    def box(self, low, high, bevel=BEVEL, along=(0, 0, 1), without=()):
        """A box with its edges taken off. Without are the sides nobody can see, such as (2, -1) for its bottom."""
        low, high = np.asarray(low, float), np.asarray(high, float)

        def corner(axis, signs):
            """The corner of a side, which is as far in as the bevel on the other two axes."""
            place = np.where(np.asarray(signs) > 0, high, low)
            inset = np.asarray(signs, float) * bevel
            inset[axis] = 0
            for other, sign in without:
                if signs[other] == sign:
                    inset[other] = 0
            return place - inset

        def normal(axis, sign):
            return np.eye(3)[axis] * sign

        def grain(axis):
            return along if abs(np.asarray(along, float)[axis]) < 0.9 else np.eye(3)[(axis + 1) % 3]

        for axis, sign in product(range(3), (-1, 1)):
            if (axis, sign) in without:
                continue
            u, v = (axis + 1) % 3, (axis + 2) % 3
            signs = []
            for su, sv in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                one = [0, 0, 0]
                one[axis], one[u], one[v] = sign, su, sv
                signs.append(one)
            self.face([corner(axis, s) for s in signs], [normal(axis, sign)] * 4, grain(axis))
        if not bevel:
            return
        for axis in range(3):  # The edges that run along this axis.
            u, v = (axis + 1) % 3, (axis + 2) % 3
            for su, sv in product((-1, 1), repeat=2):
                if (u, su) in without or (v, sv) in without:
                    continue
                ends = []
                for end in (-1, 1):
                    one = [0, 0, 0]
                    one[axis], one[u], one[v] = end, su, sv
                    ends.append(one)
                self.face([corner(u, ends[0]), corner(u, ends[1]), corner(v, ends[1]), corner(v, ends[0])],
                          [normal(u, su)] * 2 + [normal(v, sv)] * 2, np.eye(3)[axis])
        for signs in product((-1, 1), repeat=3):
            if not any((axis, signs[axis]) in without for axis in range(3)):
                self.face([corner(axis, signs) for axis in range(3)], [normal(axis, signs[axis]) for axis in range(3)], (1, 0.3, 0.2))

    def disc(self, x, y, z, radius, thickness):
        """A round clamp around a rail, with its axis along x."""
        angles = [math.radians(22.5 + 45 * i) for i in range(8)]
        rim = [np.array([0, math.cos(a), math.sin(a)]) for a in angles]
        middle = np.array([x, y, z])
        for side in (-1, 1):
            self.face([middle + side * np.array([thickness / 2, 0, 0]) + (radius - BEVEL) * r for r in rim], [[side, 0, 0]] * 8, (0, 0, 1))
        for i in range(8):
            a, b = rim[i], rim[(i + 1) % 8]
            half = np.array([thickness / 2 - BEVEL, 0, 0])
            self.face([middle - half + radius * a, middle - half + radius * b, middle + half + radius * b, middle + half + radius * a],
                      [a, b, b, a], (1, 0, 0))
            for side in (-1, 1):
                outer = side * np.array([thickness / 2, 0, 0])
                self.face([middle + side * half + radius * a, middle + side * half + radius * b, middle + outer + (radius - BEVEL) * b,
                           middle + outer + (radius - BEVEL) * a], [a, b, (side, 0, 0), (side, 0, 0)], b - a)

    def ring(self, section):
        """A band around the hole for every step of the section, a list of (half width, z) from the bottom up. It faces the hole."""
        for (half_a, z_a), (half_b, z_b) in zip(section, section[1:]):
            out, up = z_a - z_b, half_b - half_a
            length = math.hypot(out, up)
            a, b = outline(half_a), outline(half_b)
            for i, (p, q, r, s) in enumerate(zip(a, a[1:] + a[:1], b[1:] + b[:1], b)):
                normals = [(n[0] * out / length, n[1] * out / length, up / length) for _, n in (p, q, r, s)]
                self.face([(*p[0], z_a), (*q[0], z_a), (*r[0], z_b), (*s[0], z_b)], normals,
                          (0, 0, 1) if abs(out) > abs(up) else (q[0][0] - p[0][0], q[0][1] - p[0][1], 0))

    def wall(self, line, low, high):
        """An upright wall along a line of (x, y) places. It faces the side on the left of the line."""
        for (xa, ya), (xb, yb) in zip(line, line[1:]):
            normal = (ya - yb, xb - xa, 0)
            self.face([(xa, ya, low), (xb, yb, low), (xb, yb, high), (xa, ya, high)], [normal] * 4, (0, 0, 1))

    def data(self):
        vertices, triangles, groups, bounds = [], [], [], []
        packed = 0
        for corners, faces in self.groups:
            places = np.array([corner[0] for corner in corners])
            middle, reach = (places.max(axis=0) + places.min(axis=0)) / 2, (places.max(axis=0) - places.min(axis=0)) / 2
            groups.append((len(corners), len(vertices), len(faces), packed))
            packed += (3 * len(faces) + 3) // 4 * 4  # The game keeps the corners of a group in bytes, four at a time.
            bounds.append((*middle, *(reach + 0.001)))
            triangles += [tuple(len(vertices) + i for i in face) for face in faces]
            vertices += corners

        def packed_vector(vector, last):
            bits = [round((c + 1) / 2 * 1023) for c in vector]
            return struct.pack("<I", bits[0] | bits[1] << 10 | bits[2] << 20 | last << 30)

        count = struct.pack("<I", len(vertices))
        data = struct.pack("<II", 2, 3 * len(triangles)) + b"".join(struct.pack("<3H", *t) for t in triangles)
        data += struct.pack("<fI", SIZE, 0) + count
        data += b"".join(struct.pack("<3h", *(round(c / SIZE * 32767) for c in v[0])) for v in vertices)
        data += count + b"".join(struct.pack("<2e", *v[2]) for v in vertices)
        data += struct.pack("<I", 0)
        data += count + b"\xff\xff\xff\xff" * len(vertices)
        data += count + b"".join(packed_vector(v[1], 1) for v in vertices)
        data += count + b"".join(packed_vector(v[3], 3) for v in vertices)  # The texture is never mirrored.
        data += struct.pack("<II", 0, 0)
        data += struct.pack("<I", len(groups)) + b"".join(struct.pack("<4I", *g) for g in groups)
        data += struct.pack("<I", len(bounds)) + b"".join(struct.pack("<6f", *b) for b in bounds)
        places = np.array([v[0] for v in vertices])
        return data, len(vertices), 3 * len(triangles), (places.max(axis=0) + places.min(axis=0)) / 2, (places.max(axis=0) - places.min(axis=0)) / 2


def outline(half):
    """The corners of a square hole with round corners, and which way is out there."""
    straight = 0.569 + (half - OPENING) / (FLANGE - OPENING) * 0.019
    radius = half - straight
    points = []
    for turn in range(4):
        for x, y in CORNER:
            place = (straight + radius * x, straight + radius * y)
            out = (x / math.hypot(x, y), y / math.hypot(x, y))
            for _ in range(turn):
                place, out = (-place[1], place[0]), (-out[1], out[0])
            points.append((place, out))
    return points


def mirrored(pair):
    return (pair, (-pair[1], -pair[0]))


def rails(mesh, pairs, low, high, bevel_ends=False):
    ends = () if bevel_ends else ((2, -1), (2, 1))
    for pair in pairs:
        for left, right in mirrored(pair):
            mesh.box((left, RAIL_Y[0], low), (right, RAIL_Y[1], high), without=ends)


def rung(mesh, z, slimmer=0.0):
    mesh.box((-INNER_RAIL[0], RUNG_Y[0] + slimmer, z - RUNG_HALF_HEIGHT + slimmer),
             (INNER_RAIL[0], RUNG_Y[1] - slimmer, z + RUNG_HALF_HEIGHT - slimmer), along=(1, 0, 0), without=((0, -1), (0, 1)))


def clamps(mesh, z):
    """What holds the three rails of a side together."""
    for side in (-1, 1):
        mesh.disc(side * 0.4195, 0.700, z, 0.0585, 0.057)
        left, right = sorted((side * 0.305, side * 0.340))
        mesh.box((left, RUNG_Y[0], z - 0.057), (right, RUNG_Y[1], z + 0.057), without=((0, -1), (0, 1)))


def panels(mesh, low, high):
    """The walls behind the ladder and opposite it. The cloth covers the rest."""
    half = [(0.0, 0.767), (0.229, 0.767), (0.229, 0.744), (0.235, 0.739), (0.375, 0.739), (0.380, 0.744), (0.380, 0.767), (0.572, 0.767),
            (0.572, 0.775)]
    mesh.wall([(x, y) for x, y in reversed(half)] + [(-x, y) for x, y in half[1:]], low, high)
    mesh.wall([(-0.225, -0.775), (-0.225, -0.757), (-0.220, -0.752), (0.220, -0.752), (0.225, -0.757), (0.225, -0.775)], low, high)


def collar(low, high, behind):
    """A solid stretch of wall, set off from what is behind it."""
    return [(behind, low), (OPENING + 0.005, low), (OPENING, low + BEVEL), (OPENING, high - BEVEL), (OPENING + 0.005, high), (behind, high)]


def build_ladder():
    mesh = Mesh()
    rails(mesh, [INNER_RAIL], BOTTOM, 1.2851, bevel_ends=True)
    for z in (-0.4900, -0.24575, 0.0025):
        rung(mesh, z)
    clamps(mesh, 0.498)
    for left, right in mirrored((0.257, 0.482)):
        mesh.box((left, 0.633, -0.480), (right, 0.775, -0.414), without=((1, 1), (2, -1)))
    # The hatch has no underside there, as its plate hides it.
    mesh.ring([(FLANGE, -0.495), (OPENING, -0.495), (OPENING, -0.4545), (OPENING + 0.005, -0.450), (FLANGE, -0.450)])
    mesh.ring(collar(-0.0995, -0.0745, FLANGE))
    panels(mesh, -0.450, -0.100)
    return mesh


def build_ladder_top():
    """At rest every surface is a millimetre inside the ladder, so none of it shows."""
    slimmer = 0.001
    mesh = Mesh()
    for left, right in mirrored(INNER_RAIL):
        mesh.box((left + slimmer, RAIL_Y[0] + slimmer, 1.2851 - TOP_RISE - 0.02), (right - slimmer, RAIL_Y[1] - slimmer, 1.2851 - slimmer),
                 without=((2, -1),))
    for z in (1.0005, 1.2495):
        rung(mesh, z, slimmer)
    return mesh


def build_shaft(height, lid_rise):
    """Returns the mesh, and how far below its place in the hatch another ring of cloth goes, if there is room for one.

    A lid that rises needs a slot in the walls to slide into. There the slot takes the place of the solid wall above the cloth.
    """
    mesh = Mesh()
    low = OUTSIDE_WALL_TOP - height
    high = -0.495
    rails(mesh, [INNER_RAIL, *OUTER_RAILS], OUTSIDE_LADDER_TOP - height, BOTTOM)
    first = OUTSIDE_LAST_RUNG - height
    steps = round((-0.49 - first) / RUNG_SPACING)
    for step in range(1, steps):
        rung(mesh, first + (-0.49 - first) * step / steps)
    cloth = CLOTH_BOUNDS[1][2] * 2
    if high - low < cloth + 0.1:
        mesh.ring(collar(low, high, FLANGE))
        return mesh, None
    if lid_rise:
        slot = OUTSIDE_LID[0] + lid_rise - height - 0.006, OUTSIDE_LID[1] + lid_rise - height + 0.002
        ledge = slot[1] + 0.010
        top = ledge + cloth
        assert high <= top < high + 0.005, "The cloth has to end in the hatch above"
        mesh.ring(collar(low, slot[0], FLANGE))
        mesh.ring([(0.795, slot[0]), (0.795, top)])
        mesh.ring(collar(slot[1], ledge, FLANGE))
    else:
        top = high - 0.110
        mesh.ring(collar(top, high, FLANGE))
        mesh.ring([(0.795, top - cloth), (0.795, top)])
        mesh.ring(collar(low, top - cloth, FLANGE))
    panels(mesh, top - cloth, top)
    clamps(mesh, top - cloth / 2)
    return mesh, top + 0.100


def material_hash(path):
    """CRC-32 of the lower-case path without the usual inversions."""
    return zlib.crc32(path.lower(), 0xFFFFFFFF) ^ 0xFFFFFFFF


assert material_hash(CLOTH) == 0x9116AECA, "The hatch has this number for its cloth"


def build_nif(name, pieces):
    """Pieces are a mesh name, how many indices and vertices it has, its middle and reach, its material and its height."""
    strings = [name.encode(), b"MaterialID"]
    types = [b"NiNode", b"BSGeometry", b"NiIntegerExtraData", b"BSLightingShaderProperty"]

    def text(value):
        if value not in strings:
            strings.append(value)
        return strings.index(value)

    def transform(z):
        return struct.pack("<3f9ff", 0, 0, z, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1)

    first = 1  # The root comes before the pieces, and each piece before its material.
    children = [first + 3 * i for i in range(len(pieces))]
    kinds, blocks = [0], [struct.pack("<IIiI", 0, 0, -1, 14) + transform(0) + struct.pack("<i", -1) +
                          struct.pack(f"<I{len(children)}i", len(children), *children)]
    for index, (mesh_name, indices, vertices, middle, reach, material, z) in zip(children, pieces):
        block = struct.pack("<IIiiI", text(name.encode() + b":" + str(index).encode()), 1, index + 1, -1, 14) + transform(z) + struct.pack("<i", -1)
        block += struct.pack("<4f", *middle, float(np.linalg.norm(reach))) + struct.pack("<6f", *middle, *reach)
        block += struct.pack("<iii", -1, index + 2, -1) + struct.pack("<BIIII", 1, indices, vertices, 64, len(mesh_name)) + mesh_name + bytes(3)
        kinds += [1, 2, 3]
        blocks += [block, struct.pack("<II", 1, material_hash(material)), struct.pack("<IIi", text(material), 0, -1)]

    def short(value):
        return struct.pack("<B", len(value) + 1) + value + b"\0"

    data = b"Gamebryo File Format, Version 20.2.0.7\n" + struct.pack("<IBIII", 0x14020007, 1, 12, len(blocks), 173)
    data += short(b"") + struct.pack("<I", 3) + short(b"OSF Seamless Spaceships") + short(b"")
    data += struct.pack("<H", len(types)) + b"".join(struct.pack("<I", len(t)) + t for t in types)
    data += b"".join(struct.pack("<H", kind) for kind in kinds) + b"".join(struct.pack("<I", len(b)) for b in blocks)
    data += struct.pack("<II", len(strings), max(map(len, strings))) + b"".join(struct.pack("<I", len(s)) + s for s in strings)
    return data + struct.pack("<I", 0) + b"".join(blocks) + struct.pack("<II", 1, 0)


def main():
    files = {}

    def add(name, mesh, cloth_z=None):
        data, vertices, indices, middle, reach = mesh.data()
        digest = hashlib.sha1(data).hexdigest()
        files[f"Geometries/{digest[:20]}/{digest[20:40]}.mesh"] = data
        pieces = [(f"{digest[:20]}\\{digest[20:40]}".encode(), indices, vertices, middle, reach, PLASTIC, 0.0)]
        if cloth_z is not None:
            pieces.append((*CLOTH_MESH, *map(np.array, CLOTH_BOUNDS), CLOTH, CLOTH_LOCAL_Z + cloth_z))
        files[f"Meshes/{FOLDER}/{name}.nif"] = build_nif(name, pieces)
        print(f"{name}: {vertices} vertices, {indices // 3} triangles, z {middle[2] - reach[2]:.3f} to {middle[2] + reach[2]:.3f}")

    add("HatchLadder", build_ladder())
    add("HatchLadderTop", build_ladder_top())
    for height, lid_rise in SHAFTS.items():
        add(f"HatchShaft{round(height * 100)}", *build_shaft(height, lid_rise))
    for folder in ("Geometries", "Meshes"):
        shutil.rmtree(ASSETS / folder, ignore_errors=True)
    for name, data in files.items():
        file = ASSETS / name
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data)
    print(f"{len(files)} files in {ASSETS}")


if __name__ == "__main__":
    main()
