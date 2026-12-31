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
