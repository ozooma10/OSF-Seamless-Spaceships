"""Unit tests for the private RoomRenderState binary decoder and scene diff."""

import struct
import unittest

from renderer_state import (
    FLAG_EXPOSURE_MATCHED,
    FLAG_VALID_CONSTANTS,
    FLAG_VALID_LIGHTING,
    FLAG_VALID_RENDER_SETTINGS,
    HEADER,
    SAMPLE,
    decode,
    diff_states,
    format_tex_key,
    summarize_window,
    validate_fixture,
)


VALID_FLAGS = FLAG_VALID_CONSTANTS | FLAG_EXPOSURE_MATCHED | FLAG_VALID_RENDER_SETTINGS | FLAG_VALID_LIGHTING


def pack_sample(
    tick,
    scene=0x01000002,
    *,
    thread=1,
    lighting=0x01000010,
    node=0x01000005,
    flags=VALID_FLAGS,
    light_count=4,
    rs_flags0=(1 << 5),
    tonemapper=3,
    lut_key=(0x11223344, 0x00736464, 0xAABBCCDD),
    lut_weight=1.0,
    ibl_key=(0x55667788, 0x00736464, 0x12345678),
    ev_clamped=4,
    refl_probe_count=2,
):
    lut_keys = [*lut_key, 0, 0, 0, 0, 0, 0, 0, 0, 0]
    ibl_keys = [*ibl_key, 0, 0, 0]
    refl_desc = [refl_probe_count] + [0] * 11
    return SAMPLE.pack(
        tick, thread, scene, lighting, node, flags, light_count,
        rs_flags0, 0,
        1, 4.0, tonemapper, 0x0001,
        0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0, 0,
        lut_weight, 0.0, 0.0, 0.0, *lut_keys, 0x30000001, 0, 0, 0,
        *ibl_keys, 0x30000001, 0,
        light_count, ev_clamped, 1, 0xDEADBEEF, 0, light_count, 0, 0,
        3.5, 3.5, 20000.0, light_count, 0x01000001, 0x01000002, 0, 0, 0, 0, 0, 0,
        0.0, 5.0 / 96.0, 0.18, 0.0, 0.0, 0.0, 0.0, 5.0 / 96.0,
        0, 0, 0, 0,
        *refl_desc,
        0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0, 0.0, 0.0, 0,
        *([0] * 44),
        *([0] * 8),
        *([0] * 12),
        0, 0, 0, 0,
        *([0] * 28),
        *([0] * 8),
        1.0, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0,
    )


def pack_trace(*rows, pid=42, hz=10_000_000):
    return HEADER.pack(len(rows), pid, hz) + b"".join(rows)


class RendererStateTest(unittest.TestCase):
    def test_struct_size_matches_cpp(self):
        self.assertEqual(HEADER.size, 16)
        self.assertEqual(SAMPLE.size, 896)

    def test_fixture_validation_requires_ev4_control_or_supported_override(self):
        session = {"mode": "isolated"}
        files = {"OSFDockedRoom.esm", "Floor.nif", "RoomObserver.dll", "RoomRenderState.dll"}
        for override in (
            set(),
            {"OSFChamberTonemap.esm"},
            {"OSFChamberSpaceCube.esm"},
            {"OSFChamberReflectionProbe.esm"},
            {"OSFChamberCombined.esm"},
            {"OSFChamberCombined5k.esm"},
            {"OSFAirlockVolumeParity.esm"},
            {"OSFAirlockLightParity.esm"},
            {"OSFAirlockEnvelopeParity.esm"},
            {"OSFAirlockLightParity.esm", "RoomContinuity.dll"},
            {"OSFAirlockEnvelopeParity.esm", "RoomContinuity.dll"},
        ):
            result = dict(runtime="1.16.244.0", hashes=dict.fromkeys(files | override))
            validate_fixture(session, result)
            for extra in ("OSFChamberEV2.esm", "OSFChamberLights.esm", "OSFChamberCubemap.esm", "RoomExposure.dll"):
                with self.assertRaises(ValueError):
                    validate_fixture(session, {**result, "hashes": {**result["hashes"], extra: None}})
            del result["hashes"]["RoomRenderState.dll"]
            with self.assertRaises(ValueError):
                validate_fixture(session, result)
        # Reject combining two overrides at once.
        both = dict(runtime="1.16.244.0",
                    hashes=dict.fromkeys(files | {"OSFChamberTonemap.esm", "OSFChamberSpaceCube.esm"}))
        with self.assertRaises(ValueError):
            validate_fixture(session, both)

    def test_decode_and_tex_key_formatting(self):
        self.assertIsNone(format_tex_key(0, 0, 0))
        self.assertEqual(format_tex_key(0x11223344, 0x00736464, 0xAABBCCDD), "AABBCCDD/11223344.dds")
        raw = pack_trace(pack_sample(200), pack_sample(100))
        rows = decode(raw, 42)
        self.assertEqual([r["tick"] for r in rows], [100, 200])
        self.assertEqual(rows[0]["tonemap"]["operator"], "Hable")
        self.assertEqual(rows[0]["lut"][0]["tex"], "AABBCCDD/11223344.dds")
        self.assertEqual(rows[0]["ibl"]["tex0"], "12345678/55667788.dds")
        self.assertEqual(rows[0]["reflectionProbeDesc"][0], 2)
        for bad, pid in [(raw, 43), (raw[:-1], 42), (pack_trace(pack_sample(0)), 42), (pack_trace(), 42)]:
            with self.assertRaises(ValueError):
                decode(bad, pid)

    def test_window_coverage_and_scene_diff(self):
        ship_rows = [pack_sample(t, scene=0x01000002, tonemapper=3, refl_probe_count=4)
                     for t in (100_000, 300_000, 450_000)]
        room_rows = [pack_sample(t, scene=0x01000001, tonemapper=1, lut_key=(0, 0, 0), lut_weight=0.0, refl_probe_count=0)
                     for t in (600_000, 800_000, 950_000)]
        rows = decode(pack_trace(*ship_rows, *room_rows), 42)
        before = summarize_window(rows, 50_000, 500_000)
        held = summarize_window(rows, 550_000, 1_000_000)
        crossing = summarize_window(rows, 50_000, 1_000_000, handoff=True)
        self.assertTrue(before["covered"])
        self.assertTrue(held["covered"])
        self.assertTrue(crossing["covered"])
        self.assertEqual(crossing["scenes"], ["01000002", "01000001"])

        diff = diff_states(before, held)
        self.assertEqual(diff["changed"]["tonemap"]["before"]["operator"], "Hable")
        self.assertEqual(diff["changed"]["tonemap"]["held"]["operator"], "ACESReference")
        self.assertEqual(len(diff["changed"]["lut"]["before"]), 1)
        self.assertEqual(len(diff["changed"]["lut"]["held"]), 0)
        self.assertEqual(diff["changed"]["reflectionProbeDesc"]["changedIndices"],
                         [dict(index=0, before=4, held=0)])
        self.assertIn("exposure", diff["unchanged"])
        self.assertIn("hdrComposite", diff["unchanged"])

    def test_missing_constants_flag_fails_coverage(self):
        rows = decode(pack_trace(
            pack_sample(100_000, flags=VALID_FLAGS & ~FLAG_EXPOSURE_MATCHED),
            pack_sample(200_000),
            pack_sample(300_000),
        ), 42)
        self.assertFalse(summarize_window(rows, 50_000, 350_000)["covered"])


if __name__ == "__main__":
    unittest.main()
