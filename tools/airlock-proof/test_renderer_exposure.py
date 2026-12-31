"""Reject incomplete or ambiguous evidence independently of the visual score."""

import unittest

from renderer_exposure import HEADER, SAMPLE, decode, interval, validate_fixture, view_samples


def sample(tick, stage, *values, thread=1, key=2, mode=1):
    return SAMPLE.pack(tick, thread, stage, key, mode, *values, *([0] * (8 - len(values))))


def trace(*rows):
    return HEADER.pack(len(rows), 5, 10_000_000) + b"".join(rows)


class RendererExposureTest(unittest.TestCase):
    def test_traced_original_and_ev2_only(self):
        session = {"mode": "isolated"}
        files = {"OSFDockedRoom.esm", "Floor.nif", "RoomObserver.dll", "RoomExposure.dll"}
        for override in (set(), {"OSFChamberEV2.esm"}):
            result = dict(runtime="1.16.244.0", hashes=dict.fromkeys(files | override))
            validate_fixture(session, result)
            for extra in ("OSFChamberLights.esm", "OSFChamberCubemap.esm"):
                with self.assertRaises(ValueError):
                    validate_fixture(session, {**result, "hashes": {**result["hashes"], extra: None}})
            del result["hashes"]["RoomExposure.dll"]
            with self.assertRaises(ValueError):
                validate_fixture(session, result)

    def test_clock_and_ownership(self):
        raw = trace(sample(100, 2, 4))
        self.assertEqual(decode(raw, 5)[0][0], 100)
        for bad, pid in [(raw, 6), (raw[:-1], 5), (trace(sample(0, 6)), 5), (trace(), 5)]:
            with self.assertRaises(ValueError):
                decode(bad, pid)

    def test_branch_and_multiplier_are_both_required(self):
        rows = decode(trace(
            sample(10, 4, 2, 2, 4),
            sample(11, 5, 2, 4, 16, thread=2),
            sample(12, 6, 0, 5 / 24),
            sample(13, 6, 0, 5 / 96, thread=2),
            sample(14, 6, 0, 5 / 24),
            sample(15, 4, 2, 2, 4),
            sample(16, 6, 0, 5 / 96),
            sample(17, 6, 0, 0)), 5)
        self.assertEqual([(m, v) for _, _, m, v, _ in view_samples(rows)], [
            ("fixed", 2), ("camera", 4), ("unknown", None), ("unknown", None), ("auto", None)])

    def test_coverage_requires_one_scene_and_no_100ms_gap(self):
        rows = decode(trace(sample(10, 2, 4), sample(20, 3, 4)), 5)
        views = [(t, "main", "fixed", 4, 5 / 96) for t in (10, 500_010, 1_000_010)]
        self.assertTrue(interval(rows, views, 0, 1_100_000)["covered"])
        self.assertFalse(interval(rows, views, 0, 2_000_010)["covered"])
        self.assertFalse(interval(rows, views + [(1_000_020, "other", "fixed", 4, 5 / 96)],
                                  0, 1_100_000)["covered"])

    def test_one_handoff_without_interleaved_views(self):
        rows = decode(trace(sample(10, 2, 4), sample(20, 3, 4)), 5)
        views = [(n * 250_000, scene, "fixed", 4, 5 / 96)
                 for n, scene in enumerate(("ship", "ship", "room", "room", "ship"))]
        self.assertTrue(interval(rows, views, 0, 900_000, handoff=True)["covered"])
        self.assertFalse(interval(rows, views, 0, 1_000_000, handoff=True)["covered"])
