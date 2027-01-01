"""Synthetic entry frames, independent of the saved airlock captures."""

import itertools
import os
import struct
import unittest
from pathlib import Path

import numpy as np

from chamber_lights import (
    ENVELOPE_CENTER_Z,
    ENVELOPE_HALF_EXTENTS,
    FOG_NONE,
    LINING_B,
    LINING_ROOM,
    TONEMAP_FORM,
    TRUE_DECK_LINING_Z,
    XVL2_FOGV_OFFSET,
    XVL2_FOG_WEIGHT_OFFSET,
    XVL2_PROBE_FLAGS_OFFSET,
    build_override,
    build_tonemap_refl,
)
from entry_exposure import measure, pair, tone_error_bound
from ship_edge import floor_fields
from transition_room import LOCAL, build, records
from pack_ships import read_records


class LightOverrideTest(unittest.TestCase):
    def test_reject_another_fixture(self):
        for options in (
            {}, {"ship_cubemap": True}, {"space_cubemap": True}, {"exposure_ev2": True},
            {"tonemap_refl": b"x"}, {"reflection_probe": True}, {"combined_refl": b"x"}, {"combined_5k_refl": b"x"},
            {"volume_parity_refl": b"x"}, {"light_parity_refl": b"x"}, {"envelope_parity_refl": b"x"},
            {"true_deck_parity_refl": b"x"},
        ):
            with self.assertRaises(ValueError):
                build_override(build(docked=True), **options)

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_fixed_exposure_is_the_only_preset_difference(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        presets = {form: dict(items) for _, form, _, items in read_records(master, {b"IMGS"})
                   if form in (0x7CCC9, 0x3605E)}
        ev4, ev2 = presets[0x7CCC9], presets[0x3605E]
        self.assertEqual(ev4[b"EDID"], b"LGT_LUT_Int_NoLut_Ev4\0")
        self.assertEqual(ev2[b"EDID"], b"LGT_LUT_Int_NoLut_Ev2\0")
        # Other settings also contain 4.0. Change only the first such value
        # after the fixed mode tag, then compare the entire settings block.
        settings = ev4[b"REFL"]
        start = settings.index(b"EXPOSURE_MODE_FIXED\0")
        original = b"Replace\0" + struct.pack("<ff", 4, 1)
        changed = b"Replace\0" + struct.pack("<ff", 2, 1)
        self.assertIn(original, settings[start:])
        self.assertEqual(ev2[b"REFL"], settings[:start] + settings[start:].replace(original, changed, 1))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_only_the_chamber_and_its_volume_select_ev2(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, ship_cubemap=True, exposure_ev2=True)
        base = {form: items for _, form, items in records(source) if form is not None}
        room, volume = LOCAL | 0x802, LOCAL | 0x8B7
        old, new = struct.pack("<I", 0x7CCC9), struct.pack("<I", 0x3605E)
        self.assertEqual(base[room][b"XCIM"], old)
        self.assertEqual(base[volume][b"XVL2"].count(old), 1)
        patch = build_override(source, exposure_ev2=True)
        header, cell, effect = [row for row in records(patch) if row[1] is not None]
        self.assertEqual(header[2][b"ONAM"], struct.pack("<I", volume))
        self.assertEqual(cell, (b"CELL", room, {**base[room], b"XCIM": new}))
        self.assertEqual(effect, (b"REFR", volume, {
            **base[volume], b"XVL2": base[volume][b"XVL2"].replace(old, new),
        }))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_cubemap_overrides_only_the_chamber_environment(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        room = LOCAL | 0x802
        cell = next(items for _, form, items in records(source) if form == room)
        self.assertEqual(cell[b"XEMP"], b"Data\\Textures\\cubemaps\\blackcube.dds\0")
        for flag, expected in (
            ({"ship_cubemap": True}, b"data\\Textures\\Cubemaps\\Cell_ShipInteriorCube.dds\0"),
            ({"space_cubemap": True}, b"Data\\Textures\\Cubemaps\\Cell_SpaceCube.dds\0"),
        ):
            patch = build_override(source, **flag)
            rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
            self.assertEqual(len(rows), 2)
            self.assertNotIn(b"ONAM", rows[0][2])
            self.assertEqual(rows[1], (b"CELL", room, {**cell, b"XEMP": expected}))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_only_chamber_light_bases_change(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        base = {form: items for _, form, items in records(source) if form is not None}
        patch = build_override(source)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        lights = [LOCAL | i for i in (0x8B4, 0x8B5, 0x8B6)]
        self.assertEqual([f for _, f, _ in rows], [0, LOCAL | 0x802, *lights])
        self.assertEqual(rows[0][2][b"ONAM"], struct.pack("<3I", *lights))
        self.assertEqual(rows[1], (b"CELL", LOCAL | 0x802, base[LOCAL | 0x802]))
        for kind, form, items in rows[2:]:
            self.assertEqual(kind, b"REFR")
            self.assertEqual(base[form][b"NAME"], struct.pack("<I", 0x2997EA))
            self.assertEqual(items, {**base[form], b"NAME": struct.pack("<I", 0x27BB)})

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_tonemap_override_changes_only_chamber_tonemap_and_lut(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        ev4 = next(dict(items)[b"REFL"] for _, form, _, items in read_records(master, {b"IMGS"}) if form == 0x7CCC9)
        patched = build_tonemap_refl(master)
        self.assertEqual(len(patched), len(ev4) + 28)
        self.assertIn(b"EXPOSURE_MODE_FIXED\0", patched)
        self.assertIn(b"Effects\\LUTs\\LGT_LUT_Space_curve.dds\0", patched)
        self.assertIn(b"\x01\x06\x00Hable\0", patched)
        self.assertNotIn(b"ACESReference", patched)
        # Header before OBJT length and fixed exposure block remain bit-exact with 0007CCC9.
        self.assertEqual(patched[:4708], ev4[:4708])
        self.assertEqual(patched[4712:5353], ev4[4712:5353])
        self.assertEqual(patched[5392:5886], ev4[5356:5850])

        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, exposure_ev2=True, tonemap_refl=patched)
        base = {form: items for _, form, items in records(source) if form is not None}
        room, volume = LOCAL | 0x802, LOCAL | 0x8B7
        old, new = struct.pack("<I", 0x7CCC9), struct.pack("<I", TONEMAP_FORM)
        patch = build_override(source, tonemap_refl=patched)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        self.assertEqual([f for _, f, _ in rows], [0, TONEMAP_FORM, room, volume])
        self.assertEqual(rows[0][2][b"ONAM"], struct.pack("<I", volume))
        self.assertEqual(rows[1], (b"IMGS", TONEMAP_FORM, {b"EDID": b"OSFChamberTonemapEV4\0", b"REFL": patched}))
        self.assertEqual(rows[2], (b"CELL", room, {**base[room], b"XCIM": new}))
        self.assertEqual(rows[3], (b"REFR", volume, {
            **base[volume], b"XVL2": base[volume][b"XVL2"].replace(old, new),
        }))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_reflection_probe_override_flips_only_xvl2_probe_bit(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, space_cubemap=True, reflection_probe=True)
        base = {form: items for _, form, items in records(source) if form is not None}
        room, volume = LOCAL | 0x802, LOCAL | 0x8B7
        old_xvl2 = base[volume][b"XVL2"]
        self.assertEqual(len(old_xvl2), 85)
        self.assertEqual(struct.unpack_from("<I", old_xvl2, XVL2_PROBE_FLAGS_OFFSET)[0], 0)
        patch = build_override(source, reflection_probe=True)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        self.assertEqual([f for _, f, _ in rows], [0, room, volume])
        self.assertEqual(rows[0][2][b"ONAM"], struct.pack("<I", volume))
        self.assertEqual(rows[1], (b"CELL", room, base[room]))
        new_xvl2 = rows[2][2][b"XVL2"]
        self.assertEqual(len(new_xvl2), 85)
        self.assertEqual(struct.unpack_from("<I", new_xvl2, XVL2_PROBE_FLAGS_OFFSET)[0], 1)
        self.assertEqual(new_xvl2[:XVL2_PROBE_FLAGS_OFFSET], old_xvl2[:XVL2_PROBE_FLAGS_OFFSET])
        self.assertEqual(new_xvl2[XVL2_PROBE_FLAGS_OFFSET + 4:], old_xvl2[XVL2_PROBE_FLAGS_OFFSET + 4:])
        self.assertEqual(rows[2], (b"REFR", volume, {**base[volume], b"XVL2": new_xvl2}))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_combined_override_applies_only_four_proven_chamber_fixes(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        patched = build_tonemap_refl(master)
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, reflection_probe=True, combined_refl=patched)
        base = {form: items for _, form, items in records(source) if form is not None}
        room, volume = LOCAL | 0x802, LOCAL | 0x8B7
        lights = [LOCAL | i for i in (0x8B4, 0x8B5, 0x8B6)]
        old_imgs, new_imgs = struct.pack("<I", 0x7CCC9), struct.pack("<I", TONEMAP_FORM)
        patch = build_override(source, combined_refl=patched)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        self.assertEqual([f for _, f, _ in rows], [0, TONEMAP_FORM, room, *lights, volume])
        self.assertEqual(rows[0][2][b"ONAM"], struct.pack("<4I", *lights, volume))
        self.assertEqual(rows[1], (b"IMGS", TONEMAP_FORM, {b"EDID": b"OSFChamberTonemapEV4\0", b"REFL": patched}))
        self.assertEqual(rows[2], (b"CELL", room, {
            **base[room], b"XCIM": new_imgs, b"XEMP": b"Data\\Textures\\Cubemaps\\Cell_SpaceCube.dds\0",
        }))
        for kind, form, items in rows[3:6]:
            self.assertEqual(kind, b"REFR")
            self.assertEqual(items, {**base[form], b"NAME": struct.pack("<I", 0x27BB)})
        old_xvl2 = base[volume][b"XVL2"]
        expected_xvl2 = old_xvl2.replace(old_imgs, new_imgs)
        expected_xvl2 = (
            expected_xvl2[:XVL2_PROBE_FLAGS_OFFSET]
            + struct.pack("<I", 1)
            + expected_xvl2[XVL2_PROBE_FLAGS_OFFSET + 4:]
        )
        self.assertEqual(rows[6], (b"REFR", volume, {**base[volume], b"XVL2": expected_xvl2}))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_combined_5k_override_keeps_original_chamber_lights(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        patched = build_tonemap_refl(master)
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, combined_refl=patched, combined_5k_refl=patched)
        base = {form: items for _, form, items in records(source) if form is not None}
        room, volume = LOCAL | 0x802, LOCAL | 0x8B7
        old_imgs, new_imgs = struct.pack("<I", 0x7CCC9), struct.pack("<I", TONEMAP_FORM)
        patch = build_override(source, combined_5k_refl=patched)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        self.assertEqual([f for _, f, _ in rows], [0, TONEMAP_FORM, room, volume])
        self.assertEqual(rows[0][2][b"ONAM"], struct.pack("<I", volume))
        self.assertEqual(rows[1], (b"IMGS", TONEMAP_FORM, {b"EDID": b"OSFChamberTonemapEV4\0", b"REFL": patched}))
        self.assertEqual(rows[2], (b"CELL", room, {
            **base[room], b"XCIM": new_imgs, b"XEMP": b"Data\\Textures\\Cubemaps\\Cell_SpaceCube.dds\0",
        }))
        old_xvl2 = base[volume][b"XVL2"]
        expected_xvl2 = old_xvl2.replace(old_imgs, new_imgs)
        expected_xvl2 = (
            expected_xvl2[:XVL2_PROBE_FLAGS_OFFSET]
            + struct.pack("<I", 1)
            + expected_xvl2[XVL2_PROBE_FLAGS_OFFSET + 4:]
        )
        self.assertEqual(rows[3], (b"REFR", volume, {**base[volume], b"XVL2": expected_xvl2}))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_volume_parity_override_applies_to_all_three_airlock_volumes(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        patched = build_tonemap_refl(master)
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, combined_5k_refl=patched, volume_parity_refl=patched)
        base = {form: items for _, form, items in records(source) if form is not None}
        cell_a, cell_b, room = LOCAL | 0x800, LOCAL | 0x801, LOCAL | 0x802
        vol_a, vol_b, vol_r = LOCAL | 0x837, LOCAL | 0x878, LOCAL | 0x8B7
        old_imgs, new_imgs = struct.pack("<I", 0x7CCC9), struct.pack("<I", TONEMAP_FORM)
        patch = build_override(source, volume_parity_refl=patched)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        self.assertEqual([f for _, f, _ in rows], [0, TONEMAP_FORM, cell_a, vol_a, cell_b, vol_b, room, vol_r])
        self.assertEqual(rows[0][2][b"ONAM"], struct.pack("<3I", vol_a, vol_b, vol_r))
        self.assertEqual(rows[1], (b"IMGS", TONEMAP_FORM, {b"EDID": b"OSFChamberTonemapEV4\0", b"REFL": patched}))
        self.assertEqual(rows[2], (b"CELL", cell_a, base[cell_a]))
        self.assertEqual(rows[4], (b"CELL", cell_b, base[cell_b]))
        self.assertEqual(rows[6], (b"CELL", room, {
            **base[room], b"XCIM": new_imgs, b"XEMP": b"Data\\Textures\\Cubemaps\\Cell_SpaceCube.dds\0",
        }))
        for row_idx, vol_form in ((3, vol_a), (5, vol_b), (7, vol_r)):
            expected = base[vol_form][b"XVL2"].replace(old_imgs, new_imgs)
            expected = expected[:XVL2_FOGV_OFFSET] + FOG_NONE + expected[XVL2_FOGV_OFFSET + 4:]
            expected = expected[:XVL2_PROBE_FLAGS_OFFSET] + struct.pack("<I", 1) + expected[XVL2_PROBE_FLAGS_OFFSET + 4:]
            expected = expected[:XVL2_FOG_WEIGHT_OFFSET] + struct.pack("<f", 1.0) + expected[XVL2_FOG_WEIGHT_OFFSET + 4:]
            self.assertEqual(rows[row_idx], (b"REFR", vol_form, {**base[vol_form], b"XVL2": expected}))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_light_parity_override_matches_endpoint_lights_to_chamber_5k(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        patched = build_tonemap_refl(master)
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, volume_parity_refl=patched, light_parity_refl=patched)
        base = {form: items for _, form, items in records(source) if form is not None}
        cell_a, cell_b, room = LOCAL | 0x800, LOCAL | 0x801, LOCAL | 0x802
        lights_a = [LOCAL | i for i in (0x834, 0x835, 0x836)]
        lights_b = [LOCAL | i for i in (0x875, 0x876, 0x877)]
        vol_a, vol_b, vol_r = LOCAL | 0x837, LOCAL | 0x878, LOCAL | 0x8B7
        patch = build_override(source, light_parity_refl=patched)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        expected_ids = [0, TONEMAP_FORM, cell_a, *lights_a, vol_a, cell_b, *lights_b, vol_b, room, vol_r]
        self.assertEqual([f for _, f, _ in rows], expected_ids)
        self.assertEqual(rows[0][2][b"ONAM"], struct.pack("<9I", *lights_a, vol_a, *lights_b, vol_b, vol_r))
        by_form = {f: items for _, f, items in rows}
        for lf in (*lights_a, *lights_b):
            self.assertEqual(by_form[lf], {**base[lf], b"NAME": struct.pack("<I", 0x2997EA)})

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_envelope_parity_override_expands_all_three_volume_boxes(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        patched = build_tonemap_refl(master)
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, light_parity_refl=patched, envelope_parity_refl=patched)
        base = {form: items for _, form, items in records(source) if form is not None}
        patch = build_override(source, envelope_parity_refl=patched)
        by_form = {f: items for _, f, items in records(patch) if f is not None}
        for vol_form in (LOCAL | 0x837, LOCAL | 0x878, LOCAL | 0x8B7):
            vlms = by_form[vol_form][b"VLMS"]
            self.assertEqual(vlms[:-12], base[vol_form][b"VLMS"][:-12])
            self.assertEqual(struct.unpack("<3f", vlms[-12:]), struct.unpack("<3f", struct.pack("<3f", *ENVELOPE_HALF_EXTENTS)))
            pose = struct.unpack("<6f", by_form[vol_form][b"DATA"])
            orig = struct.unpack("<6f", base[vol_form][b"DATA"])
            self.assertAlmostEqual(pose[2], ENVELOPE_CENTER_Z, places=6)
            self.assertEqual((pose[0], pose[1], pose[3], pose[4], pose[5]), (orig[0], orig[1], orig[3], orig[4], orig[5]))

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_true_deck_parity_aligns_lining_to_true_deck_height(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        patched = build_tonemap_refl(master)
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        with self.assertRaisesRegex(ValueError, "only one"):
            build_override(source, envelope_parity_refl=patched, true_deck_parity_refl=patched)
        base = {form: items for _, form, items in records(source) if form is not None}
        patch = build_override(source, true_deck_parity_refl=patched)
        by_form = {f: items for _, f, items in records(patch) if f is not None}
        for lining_form in (LINING_B, LINING_ROOM):
            pose = struct.unpack("<6f", by_form[lining_form][b"DATA"])
            orig = struct.unpack("<6f", base[lining_form][b"DATA"])
            self.assertAlmostEqual(pose[2], TRUE_DECK_LINING_Z, places=6)
            self.assertEqual((pose[0], pose[1], pose[3], pose[4], pose[5]), (orig[0], orig[1], orig[3], orig[4], orig[5]))


class ExposureTest(unittest.TestCase):
    def test_uniform_brightness_change_is_correctable(self):
        before = np.array([[20, 50], [100, 80]], dtype=np.float32)
        change = pair(before, before * 2)
        self.assertEqual(change["toneErrorBound"], 0)
        self.assertEqual(change["meanChange"], change["absoluteChange"])

    def test_opposite_changes_can_cancel_in_the_mean(self):
        before = np.array([10., 90.])
        change = pair(before, before[::-1])
        self.assertEqual(change["meanChange"], 0)
        self.assertEqual(change["absoluteChange"], 80)
        self.assertEqual(change["toneErrorBound"], 40)
        self.assertEqual(change["darkerPercent"], 50)

    def test_bound_matches_exhaustive_fit_for_distinct_inputs(self):
        room = np.arange(4)
        levels = (0, 15, 20, 255)
        curves = np.array(list(itertools.combinations_with_replacement(levels, 4)))
        for values in itertools.product(levels, repeat=4):
            target = np.array(values)
            best = np.abs(curves - target).mean(axis=1).min()
            self.assertEqual(tone_error_bound(target, room), best)
        # Ties may split. The result is deliberately a lower bound.
        self.assertEqual(tone_error_bound(np.array([10, 0]), np.array([4, 4])), 0)

    @staticmethod
    def sequence(flash=False, peak=40, end=36):
        frames = np.full((40, 36, 64, 4), 80, np.uint8)
        frames[10:11 if flash else end] = 120
        ticks = np.arange(len(frames)) * 500000
        return measure(frames, ticks, dict(seconds=.49, changeFrame=10, largestChange=peak), dict(frame=end))

    def test_separate_flash_and_sustained_change(self):
        for flash in (True, False):
            with self.subTest(flash=flash):
                entry = self.sequence(flash)
                self.assertEqual(entry["before"]["frame"], 9)
                self.assertEqual(entry["peakAfterTransferMs"], 10)
                self.assertEqual(entry["peakGapMs"], 50)
                self.assertEqual(entry["change"]["absoluteChange"], 40)
                self.assertEqual(entry["heldChange"]["absoluteChange"], 0 if flash else 40)
                self.assertEqual(entry["heldRegions"]["door"], 80 if flash else 120)
                self.assertEqual(entry["holdFrames"], 11)

    def test_missing_hold_or_mismatched_peak_is_incomplete(self):
        with self.assertRaisesRegex(ValueError, "hold"):
            self.sequence(end=22)
        with self.assertRaisesRegex(ValueError, "disagree"):
            self.sequence(peak=35)
