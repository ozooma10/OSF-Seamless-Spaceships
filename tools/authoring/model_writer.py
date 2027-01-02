"""Writes models for the game: a .nif that refers to .mesh files with the geometry, and to the game's own materials by name."""

import hashlib
import math
import struct
import zlib
from itertools import product
from pathlib import Path

import numpy as np

ASSETS = Path(__file__).resolve().parents[2] / "assets"
FOLDER = "OSFSeamlessSpaceships"

SIZE = 2.0  # The corners are kept in 16 bits, up to this far from the middle.
TEXTURE_PER_METRE = 0.6
BEVEL = 0.0045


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

    def wall(self, line, low, high):
        """An upright wall along a line of (x, y) places. It faces the side on the left of the line."""
        for (xa, ya), (xb, yb) in zip(line, line[1:]):
            normal = (ya - yb, xb - xa, 0)
            self.face([(xa, ya, low), (xb, yb, low), (xb, yb, high), (xa, ya, high)], [normal] * 4, (0, 0, 1))

    def move(self, by):
        for corners, _ in self.groups:
            corners[:] = [(tuple(np.add(place, by)), *rest) for place, *rest in corners]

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


def material_hash(path):
    """CRC-32 of the lower-case path without the usual inversions."""
    return zlib.crc32(path.lower(), 0xFFFFFFFF) ^ 0xFFFFFFFF


def build_nif(name, pieces, *, bsx_flags=None):
    """Pieces are a mesh name, how many indices and vertices it has, its middle and reach, its material and its height.

    Every model of a STAT in the game has BSXFlags. The hatch parts have none, as the mod attaches them itself.
    """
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
    extras = [] if bsx_flags is None else [first + 3 * len(pieces)]
    kinds, blocks = [0], [struct.pack(f"<II{len(extras)}iiI", 0, len(extras), *extras, -1, 14) + transform(0) + struct.pack("<i", -1) +
                          struct.pack(f"<I{len(children)}i", len(children), *children)]
    for index, (mesh_name, indices, vertices, middle, reach, material, z) in zip(children, pieces):
        block = struct.pack("<IIiiI", text(name.encode() + b":" + str(index).encode()), 1, index + 1, -1, 14) + transform(z) + struct.pack("<i", -1)
        block += struct.pack("<4f", *middle, float(np.linalg.norm(reach))) + struct.pack("<6f", *middle, *reach)
        block += struct.pack("<iii", -1, index + 2, -1) + struct.pack("<BIIII", 1, indices, vertices, 64, len(mesh_name)) + mesh_name + bytes(3)
        kinds += [1, 2, 3]
        blocks += [block, struct.pack("<II", 1, material_hash(material)), struct.pack("<IIi", text(material), 0, -1)]
    if extras:
        types.append(b"BSXFlags")
        kinds.append(len(types) - 1)
        blocks.append(struct.pack("<II", text(b"BSX"), bsx_flags))

    def short(value):
        return struct.pack("<B", len(value) + 1) + value + b"\0"

    data = b"Gamebryo File Format, Version 20.2.0.7\n" + struct.pack("<IBIII", 0x14020007, 1, 12, len(blocks), 173)
    data += short(b"") + struct.pack("<I", 3) + short(b"OSF Seamless Spaceships") + short(b"")
    data += struct.pack("<H", len(types)) + b"".join(struct.pack("<I", len(t)) + t for t in types)
    data += b"".join(struct.pack("<H", kind) for kind in kinds) + b"".join(struct.pack("<I", len(b)) for b in blocks)
    data += struct.pack("<II", len(strings), max(map(len, strings))) + b"".join(struct.pack("<I", len(s)) + s for s in strings)
    return data + struct.pack("<I", 0) + b"".join(blocks) + struct.pack("<II", 1, 0)


def write_model(name, pieces, **options):
    """Pieces are a mesh of this module, its material and its height, or a piece as build_nif takes it."""
    files, built = {}, []
    for piece in pieces:
        if not isinstance(piece[0], Mesh):
            built.append(piece)
            continue
        mesh, material, z = piece
        data, vertices, indices, middle, reach = mesh.data()
        digest = hashlib.sha1(data).hexdigest()
        files[f"Geometries/{digest[:20]}/{digest[20:40]}.mesh"] = data
        built.append((f"{digest[:20]}\\{digest[20:40]}".encode(), indices, vertices, middle, reach, material, z))
        print(f"{name}: {vertices} vertices, {indices // 3} triangles, z {middle[2] - reach[2] + z:.3f} to {middle[2] + reach[2] + z:.3f}")
    files[f"Meshes/{FOLDER}/{name}.nif"] = build_nif(name, built, **options)
    for path, data in files.items():
        file = ASSETS / path
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(data)


def remove_unused_geometry():
    """The name of a .mesh is its content, so a change leaves the old one behind."""
    used = b"".join(path.read_bytes() for path in (ASSETS / "Meshes").rglob("*.nif"))
    for path in (ASSETS / "Geometries").glob("*/*.mesh"):
        if f"{path.parent.name}\\{path.stem}".encode() not in used:
            path.unlink()
            if not any(path.parent.iterdir()):
                path.parent.rmdir()
