"""Synthetic entry frames, independent of the saved airlock captures."""

import itertools
import os
import struct
import unittest
from pathlib import Path

import numpy as np

from chamber_lights import build_override
from entry_exposure import measure, pair, tone_error_bound
from ship_edge import floor_fields
from transition_room import LOCAL, build, records


class LightOverrideTest(unittest.TestCase):
    def test_reject_another_fixture(self):
        for cubemap in (False, True):
            with self.assertRaises(ValueError):
                build_override(build(docked=True), ship_cubemap=cubemap)

    @unittest.skipUnless(os.getenv("STARFIELD_DATA"), "requires local Starfield Data")
    def test_cubemap_overrides_only_the_chamber_environment(self):
        master = Path(os.environ["STARFIELD_DATA"]) / "Starfield.esm"
        source = build(docked=True, ship_floor=floor_fields(master), inset_chamber=True)
        room = LOCAL | 0x802
        cell = next(items for _, form, items in records(source) if form == room)
        self.assertEqual(cell[b"XEMP"], b"Data\\Textures\\cubemaps\\blackcube.dds\0")
        patch = build_override(source, ship_cubemap=True)
        rows = [(kind, form, items) for kind, form, items in records(patch) if form is not None]
        self.assertEqual(len(rows), 2)
        self.assertNotIn(b"ONAM", rows[0][2])
        self.assertEqual(rows[1], (b"CELL", room, {
            **cell, b"XEMP": b"data\\Textures\\Cubemaps\\Cell_ShipInteriorCube.dds\0",
        }))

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
