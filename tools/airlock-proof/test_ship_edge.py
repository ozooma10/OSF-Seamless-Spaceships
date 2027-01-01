"""Private ship edge checks. Set STARFIELD_DATA to test the installed mesh too."""

import os
import struct
import unittest
from pathlib import Path

import ship_edge
from transition_room import DECK, LOCAL, SHIP_FLOOR, build, records


class ShipEdgeTest(unittest.TestCase):
    def test_only_the_ship_floor_uses_the_new_static(self):
        def entries(payload):
            return {form: values for _, form, values in records(payload) if form is not None}

        floor = [(b"MODL", ship_edge.MODEL + b"\0")]
        with self.assertRaises(ValueError):
            build(ship_floor=floor)
        stock = entries(build(docked=True))
        variant = entries(build(docked=True, ship_floor=floor))
        self.assertEqual(variant.pop(SHIP_FLOOR), dict(floor))
        stock.pop(0)  # TES4 counts the extra STAT
        variant.pop(0)
        ref = LOCAL | 0x830
        self.assertEqual(stock[ref][b"NAME"], struct.pack("<I", DECK))
        stock[ref][b"NAME"] = struct.pack("<I", SHIP_FLOOR)
        self.assertEqual(variant, stock)

    def test_unverified_mesh_is_rejected(self):
        with self.assertRaises(ValueError):
            ship_edge.shape_floor(bytes(6897), .2)
        with self.assertRaises(ValueError):
            ship_edge.shape_sloped_floor(bytes(6897))

    def test_chamber_control_only_changes_the_floor_base(self):
        with self.assertRaises(ValueError):
            build(docked=True, inset_chamber=True)
        floor = [(b"MODL", ship_edge.MODEL + b"\0")]
        inset = build(docked=True, ship_floor=floor)
        both = build(docked=True, ship_floor=floor, inset_chamber=True)
        # Match the serialized REFR by ID, original base and exact pose.
        pose = struct.pack("<6f", -2, -2, 0, 0, 0, 0)
        old = struct.pack("<4sHI4sH", b"NAME", 4, DECK, b"DATA", len(pose)) + pose
        new = struct.pack("<4sHI4sH", b"NAME", 4, SHIP_FLOOR, b"DATA", len(pose)) + pose
        self.assertEqual(inset.count(old), 1)
        self.assertEqual(both, inset.replace(old, new))
        refs = {form: fields for kind, form, fields in records(both) if kind == b"REFR"}
        self.assertEqual(refs[LOCAL | 0x8B0][b"NAME"], struct.pack("<I", SHIP_FLOOR))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_only_the_near_collision_face_moves(self):
        data = Path(os.environ["STARFIELD_DATA"])
        stock = ship_edge.read_floor(data / "Starfield - MeshesPatch.ba2")
        for near in set(ship_edge.EDGES.values()):
            model = ship_edge.shape_floor(stock, near)
            self.assertEqual(len(stock), len(model))
            changed = [i for i in range(0, len(stock), 4) if stock[i:i+4] != model[i:i+4]]
            self.assertEqual(changed, [1068, 1092, 1132, 1144, 1180, 1192, 1260] if near else [])
            radius, = struct.unpack_from("<f", model, 960)
            half_y, = struct.unpack_from("<f", model, 1068)
            center_y, = struct.unpack_from("<f", model, 1092)
            self.assertAlmostEqual(center_y - half_y - radius, near, places=5)
            self.assertAlmostEqual(center_y + half_y + radius, 4, places=5)
            vertices = list(struct.iter_unpack("<3f", model[1104:1200]))
            self.assertAlmostEqual(min(y for x, y, z in vertices) - radius, near, places=5)
            for a, b, c, d in struct.iter_unpack("<4f", model[1200:1296]):
                distances = [a*x + b*y + c*z + d for x, y, z in vertices]
                self.assertLess(max(distances), 1e-6)
                self.assertEqual(sum(abs(v) < 1e-6 for v in distances), 4)

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_matched_floor_only_lowers_the_collision_top(self):
        data = Path(os.environ["STARFIELD_DATA"])
        stock = ship_edge.read_floor(data / "Starfield - MeshesPatch.ba2")
        inset = ship_edge.shape_floor(stock, .2)
        matched = ship_edge.shape_floor(stock, .2, match_stock=True)
        self.assertEqual(len(inset), len(matched))
        changed = [i for i in range(0, len(inset), 4) if inset[i:i+4] != matched[i:i+4]]
        self.assertEqual(changed, [1084, 1096, 1112, 1124, 1136, 1148, 1276])
        radius, = struct.unpack_from("<f", matched, 960)
        half_z, _, _, center_z = struct.unpack_from("<4f", matched, 1084)
        top_plane, = struct.unpack_from("<f", matched, 1276)
        self.assertAlmostEqual(center_z - half_z - radius, -1, places=6)
        self.assertAlmostEqual(center_z + half_z + radius, -.005272627, places=7)
        for _, _, z in struct.iter_unpack("<3f", matched[1104:1152]):
            self.assertAlmostEqual(z, -top_plane, places=7)
            self.assertAlmostEqual(z + radius, -.005272627, places=7)

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_flush_restores_only_the_stock_near_face(self):
        data = Path(os.environ["STARFIELD_DATA"])
        stock = ship_edge.read_floor(data / "Starfield - MeshesPatch.ba2")
        matched = ship_edge.shape_floor(stock, ship_edge.EDGES["Matched"], match_stock=True)
        flush = ship_edge.shape_floor(stock, ship_edge.EDGES["Flush"], match_stock=True)
        expected = bytearray(matched)
        for offset in (1068, 1092, 1132, 1144, 1180, 1192, 1260):
            expected[offset:offset+4] = stock[offset:offset+4]
        self.assertEqual(flush, expected)

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_sloped_floor_two_body_havok_structure_and_profile(self):
        data = Path(os.environ["STARFIELD_DATA"])
        stock = ship_edge.read_floor(data / "Starfield - MeshesPatch.ba2")
        sloped = ship_edge.shape_sloped_floor(stock)
        self.assertEqual(len(sloped), len(stock) + 1040)
        # Header prefix except the two physics block sizes, plus TYPE and trailing BSGeometry.
        self.assertEqual(sloped[:230], stock[:230])
        self.assertEqual(sloped[234:508], stock[234:508])
        tag0_size = struct.unpack_from("<I", sloped, 508)[0]
        self.assertEqual(struct.unpack_from("<I", sloped, 230)[0], tag0_size + 4)
        self.assertEqual(tag0_size, 6168 + 1040)
        self.assertEqual(sloped[512 + tag0_size:], stock[6680:])

        # Walk TAG0 chunks and verify framing.
        chunks = {}
        def walk(start, end):
            pos = start
            while pos + 8 <= end:
                hdr = struct.unpack_from(">I", sloped, pos)[0]
                size = hdr & 0x3FFFFFFF
                tag = sloped[pos + 4:pos + 8]
                self.assertGreaterEqual(size, 8)
                self.assertLessEqual(pos + size, end)
                chunks[tag] = (pos + 8, pos + size)
                if tag in (b"TAG0", b"INDX"):
                    walk(pos + 8, pos + size)
                pos += size
            self.assertEqual(pos, end)

        walk(512, 512 + tag0_size)
        self.assertEqual(sloped[chunks[b"TYPE"][0] - 8:chunks[b"TYPE"][1]], stock[1616:6352])
        db, de = chunks[b"DATA"]
        self.assertEqual(de - db, 1952)

        # Verify ITEM table (24 items, bodyCinfos count=2).
        ib, ie = chunks[b"ITEM"]
        items = list(struct.iter_unpack("<III", sloped[ib:ie]))
        self.assertEqual(len(items), 24)
        self.assertEqual(items[3][2], 2)
        body0_off = db + items[3][1]
        body1_off = body0_off + 192
        self.assertEqual(struct.unpack_from("<I", sloped, body0_off)[0], 4)
        self.assertEqual(struct.unpack_from("<I", sloped, body1_off)[0], 14)
        self.assertEqual(sloped[body0_off + 4:body0_off + 192], sloped[body1_off + 4:body1_off + 192])

        # Verify every PTCH offset points to a valid item index inside DATA.
        pb, pe = chunks[b"PTCH"]
        ppos = pb
        patch_map = {}
        while ppos < pe:
            tidx, cnt = struct.unpack_from("<II", sloped, ppos)
            ppos += 8
            offs = list(struct.unpack_from(f"<{cnt}I", sloped, ppos))
            ppos += 4 * cnt
            patch_map[tidx] = offs
            for off in offs:
                target_item, = struct.unpack_from("<I", sloped, db + off)
                self.assertGreater(target_item, 0)
                self.assertLess(target_item, len(items))
        self.assertEqual(ppos, pe)
        self.assertEqual(patch_map[43], [192, 384])
        self.assertEqual(len(patch_map[82]), 4)
        self.assertEqual(sum(len(v) for v in patch_map.values()), 22)

        # Validate both hknpBoxShape bodies geometrically.
        for shape_idx, vert_idx, plane_idx in ((4, 6, 7), (14, 16, 17)):
            sbase = db + items[shape_idx][1]
            radius, = struct.unpack_from("<f", sloped, sbase + 32)
            obb = struct.unpack_from("<16f", sloped, sbase + 112)
            c0, hx = obb[0:3], obb[3]
            c1, hy = obb[4:7], obb[7]
            c2, hz = obb[8:11], obb[11]
            ctr = obb[12:15]
            det = (
                c0[0] * (c1[1] * c2[2] - c1[2] * c2[1])
                - c0[1] * (c1[0] * c2[2] - c1[2] * c2[0])
                + c0[2] * (c1[0] * c2[1] - c1[1] * c2[0])
            )
            self.assertAlmostEqual(det, 1.0, places=6)
            vbase = db + items[vert_idx][1]
            pbase = db + items[plane_idx][1]
            verts = list(struct.iter_unpack("<3f", sloped[vbase:vbase + 96]))
            planes = list(struct.iter_unpack("<4f", sloped[pbase:pbase + 96]))
            for a, b, c, d in planes:
                dists = [a * x + b * y + c * z + d for x, y, z in verts]
                self.assertLess(max(dists), 1e-5)
                self.assertEqual(sum(abs(v) < 1e-5 for v in dists), 4)
            if shape_idx == 4:
                # Ramp: starts flush at y=0 / z=STOCK_TOP, climbs to stock top at y~0.801 m.
                stock_top = struct.unpack_from("<f", stock, 1112)[0] + radius
                self.assertAlmostEqual(min(y for _, y, _ in verts) - radius, 0.0, places=5)
                v_near = verts[2]  # (+x, -y, +z)
                v_far = verts[0]   # (+x, +y, +z)
                self.assertAlmostEqual(v_near[2] + radius * c2[2], ship_edge.STOCK_TOP, places=6)
                self.assertAlmostEqual(v_far[2] + radius * c2[2], stock_top, places=6)
                self.assertAlmostEqual(v_far[1] + radius * c2[1], 0.801265, places=4)
                self.assertLess(abs(max(z for _, _, z in verts) + radius - stock_top), 1e-5)
            else:
                # Plateau: flat stock top (~0 mm) spanning [0.790, 4.000 m], overlapping ramp join.
                stock_top = struct.unpack_from("<f", stock, 1112)[0] + radius
                self.assertAlmostEqual(min(y for _, y, _ in verts) - radius, ship_edge.PLATEAU_START, places=5)
                self.assertAlmostEqual(max(y for _, y, _ in verts) + radius, 4.0, places=4)
                self.assertAlmostEqual(max(z for _, _, z in verts) + radius, stock_top, places=6)
                self.assertAlmostEqual(max(z for _, _, z in verts) + radius, 0.0, places=5)
                self.assertAlmostEqual(min(z for _, _, z in verts) - radius, -1.0, places=5)
                self.assertLess(ship_edge.PLATEAU_START + radius, 0.801265)
