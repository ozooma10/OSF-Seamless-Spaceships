"""Align private RoomRenderState samples with the unmodified EV4 control films."""

import argparse
import json
import math
import struct
from collections import Counter
from itertools import groupby
from pathlib import Path

from entry_exposure import inspect_run
from score_transition_room import read_json, read_video


MAX_SAMPLES = 65536
HEADER = struct.Struct("<IIQ")
SAMPLE = struct.Struct(
    "<Q6I"        # ticks, thread, scene, lightingHandle, sceneNodeHandle, viewFlags, lightCount (32)
    "2Q"          # renderSettingsFlags0, renderSettingsFlags1 (16)
    "If2I"        # hdrExposureMode, hdrFixedEv, tonemapper, iblByteFlags (16)
    "11fI"        # tintColor[4], fadeColor[4], saturation, brightness, contrast, compositePad (48)
    "4f12I4I"     # lutWeights[4], lutKeys[4*3], lutStateFlags[4] (80)
    "6I2I"        # iblKeys[2*3], iblStateFlags[2] (32)
    "8I3f9I"      # lightValid, lightEvClamped, lightShadow, lightHash, typeCounts[4], min/max/sum, nonZero, first[8] (80)
    "8f"          # cameraExposure[8] (32)
    "4I"          # globalLightData[4] (16)
    "12I"         # reflectionProbeDesc[12] (48)
    "8fI2fI"      # probeExposureFirst4[8], nonZero, min, max, pad (48)
    "44I"         # indirectHeader[44] (176)
    "8I"          # indirectTail[8] (32)
    "12I"         # probeVolumeHeads[12] (48)
    "4I"          # probeRenderTail[4] (16)
    "28I"         # tiledBinning[28] (112)
    "8I"          # volumetricApply[8] (32)
    "7fI"         # tonemappingParams[7], tonemappingFlags (32)
)
assert HEADER.size == 16
assert SAMPLE.size == 896

FLAG_VALID_LIGHTING = 1 << 0
FLAG_VALID_LUT = 1 << 1
FLAG_VALID_HDR_COMPOSITE = 1 << 2
FLAG_VALID_HDR_ROW = 1 << 3
FLAG_VALID_IBL = 1 << 4
FLAG_VALID_CONSTANTS = 1 << 5
FLAG_EXPOSURE_MATCHED = 1 << 6
FLAG_VALID_RENDER_SETTINGS = 1 << 7

EXPOSURE_MODES = ("auto", "fixed", "camera")
TONEMAPPERS = ("none", "ACESReference", "ParamACES", "Hable")

# DXIL struct layouts verified from Indirect_s2_v0.ll and VolumetricLightingApply_s3_v0.ll
REFLECTION_PROBE_DESC_TYPES = "iiiififffiii"
INDIRECT_HEADER_TYPES = "ifffffffffffffffffffffiffffffifffffiifiiiiii"
INDIRECT_TAIL_TYPES = "ifffffii"
PROBE_RENDER_TAIL_TYPES = "iifi"
TILED_BINNING_TYPES = "iiiiiffffffiiiiiiiiiffffffii"
VOLUMETRIC_APPLY_TYPES = "fffffffi"


def _u32_to_f32(value):
    f = struct.unpack("<f", struct.pack("<I", value))[0]
    return round(f, 6) if math.isfinite(f) else None


def _decode_typed_words(words, schema):
    out = []
    for word, kind in zip(words, schema):
        out.append(_u32_to_f32(word) if kind == "f" else int(word))
    return out


def _clean_float(value, digits=6):
    return round(float(value), digits) if math.isfinite(value) else None


def format_tex_key(file_hash, ext, dir_hash):
    if file_hash == 0 and ext == 0 and dir_hash == 0:
        return None
    raw_ext = struct.pack("<I", ext).rstrip(b"\x00")
    ext_text = raw_ext.decode("ascii", errors="replace") if raw_ext and all(32 <= b < 127 for b in raw_ext) else f"{ext:08X}"
    return f"{dir_hash:08X}/{file_hash:08X}.{ext_text}"


def _unpack_sample(fields, hz):
    pos = 0

    def take(n):
        nonlocal pos
        chunk = fields[pos:pos + n]
        pos += n
        return chunk

    ticks, thread, scene, lighting_h, node_h, view_flags, light_count = take(7)
    if not ticks or not thread:
        raise ValueError("incomplete render-state record")
    rs_flags0, rs_flags1 = take(2)
    hdr_mode, hdr_fixed_ev, tonemapper, ibl_byte_flags = take(4)
    tint = take(4)
    fade = take(4)
    sat, bri, con, comp_pad = take(4)
    lut_weights = take(4)
    lut_key_words = take(12)
    lut_states = take(4)
    ibl_key_words = take(6)
    ibl_states = take(2)
    light_valid, light_ev_clamped, light_shadow, light_hash = take(4)
    light_types = take(4)
    light_min_ev, light_max_ev, light_sum_int = take(3)
    light_nonzero_int = take(1)[0]
    first_lights = take(8)
    cam_exp = take(8)
    global_light = take(4)
    refl_desc = take(12)
    probe_exp_first4 = take(8)
    probe_exp_nz, probe_exp_min, probe_exp_max, _ = take(4)
    indirect_hdr = take(44)
    indirect_tail = take(8)
    probe_vol_heads = take(12)
    probe_render_tail = take(4)
    tiled_binning = take(28)
    vol_apply = take(8)
    tm_params = take(7)
    tm_flags = take(1)[0]
    assert pos == len(fields)

    luts = []
    for i in range(4):
        key = format_tex_key(lut_key_words[i * 3], lut_key_words[i * 3 + 1], lut_key_words[i * 3 + 2])
        w = _clean_float(lut_weights[i])
        if key is not None or (w is not None and w != 0.0):
            luts.append(dict(slot=i, weight=w, tex=key, stateFlags=f"{lut_states[i]:08X}"))

    return dict(
        tick=round(ticks * 10_000_000 / hz),
        thread=thread,
        scene=f"{scene:08X}",
        lightingHandle=f"{lighting_h:08X}",
        sceneNodeHandle=f"{node_h:08X}",
        viewFlags=view_flags,
        renderSettings=dict(
            flags0=f"{rs_flags0:016X}",
            flags1=f"{rs_flags1:016X}",
            lutEnabled=bool(rs_flags0 & (1 << 5)),
            bit11=bool(rs_flags0 & (1 << 11)),
            exteriorBits=[b for b in (7, 14, 33, 37, 38, 43) if rs_flags0 & (1 << b)],
        ),
        exposure=dict(
            hdrMode=EXPOSURE_MODES[hdr_mode] if hdr_mode < len(EXPOSURE_MODES) else f"unknown({hdr_mode})",
            hdrFixedEv=_clean_float(hdr_fixed_ev),
            cameraExposure=[_clean_float(v, 8) for v in cam_exp],
        ),
        tonemap=dict(
            operator=TONEMAPPERS[tonemapper] if tonemapper < len(TONEMAPPERS) else f"unknown({tonemapper})",
            params=[_clean_float(v) for v in tm_params],
            flags=tm_flags,
        ),
        hdrComposite=dict(
            tint=[_clean_float(v) for v in tint],
            fade=[_clean_float(v) for v in fade],
            saturation=_clean_float(sat),
            brightness=_clean_float(bri),
            contrast=_clean_float(con),
            pad=comp_pad,
        ),
        lut=luts,
        ibl=dict(
            tex0=format_tex_key(ibl_key_words[0], ibl_key_words[1], ibl_key_words[2]),
            tex1=format_tex_key(ibl_key_words[3], ibl_key_words[4], ibl_key_words[5]),
            stateFlags=[f"{s:08X}" for s in ibl_states],
            byteFlags=f"{ibl_byte_flags:04X}",
        ),
        lights=dict(
            count=light_count,
            valid=light_valid,
            shadow=light_shadow,
            evClamped=light_ev_clamped,
            typeCounts=list(light_types),
            minClampEv=_clean_float(light_min_ev) if light_ev_clamped else None,
            maxClampEv=_clean_float(light_max_ev) if light_ev_clamped else None,
            sumIntensity=_clean_float(light_sum_int, 3),
            nonZeroIntensity=light_nonzero_int,
            handleHash=f"{light_hash:08X}",
            firstHandles=[f"{h:08X}" for h in first_lights if h],
        ),
        globalLightData=list(global_light),
        reflectionProbeDesc=_decode_typed_words(refl_desc, REFLECTION_PROBE_DESC_TYPES),
        probeExposure=dict(
            nonZero=probe_exp_nz,
            min=_clean_float(probe_exp_min) if probe_exp_nz else None,
            max=_clean_float(probe_exp_max) if probe_exp_nz else None,
            first4=[_clean_float(v) for v in probe_exp_first4],
        ),
        indirectHeader=_decode_typed_words(indirect_hdr, INDIRECT_HEADER_TYPES),
        indirectTail=_decode_typed_words(indirect_tail, INDIRECT_TAIL_TYPES),
        probeVolumeHeads=list(probe_vol_heads),
        probeRenderTail=_decode_typed_words(probe_render_tail, PROBE_RENDER_TAIL_TYPES),
        tiledBinning=_decode_typed_words(tiled_binning, TILED_BINNING_TYPES),
        volumetricApply=_decode_typed_words(vol_apply, VOLUMETRIC_APPLY_TYPES),
    )


def decode(raw, pid):
    if len(raw) < HEADER.size:
        raise ValueError("missing render-state header")
    count, owner, hz = HEADER.unpack_from(raw)
    if owner != pid or not hz or not 0 < count <= MAX_SAMPLES or len(raw) != HEADER.size + SAMPLE.size * count:
        raise ValueError("wrong render-state owner, clock or size")
    rows = [_unpack_sample(fields, hz) for fields in SAMPLE.iter_unpack(raw[HEADER.size:])]
    return sorted(rows, key=lambda row: row["tick"])


def _canonical_mode(items):
    counts = Counter(json.dumps(item, sort_keys=True) for item in items)
    best_json, best_count = counts.most_common(1)[0]
    return dict(value=json.loads(best_json), samples=best_count, distinct=len(counts))


STATE_KEYS = (
    "scene",
    "lightingHandle",
    "sceneNodeHandle",
    "renderSettings",
    "exposure",
    "tonemap",
    "hdrComposite",
    "lut",
    "ibl",
    "lights",
    "globalLightData",
    "reflectionProbeDesc",
    "probeExposure",
    "indirectHeader",
    "indirectTail",
    "probeVolumeHeads",
    "probeRenderTail",
    "tiledBinning",
    "volumetricApply",
)


def summarize_window(rows, start, end, *, handoff=False):
    selected = [r for r in rows if start <= r["tick"] <= end]
    stamps = [start, *(r["tick"] for r in selected), end]
    gap = max(b - a for a, b in zip(stamps, stamps[1:])) / 10000
    scenes = [scene for scene, _ in groupby(r["scene"] for r in selected)]
    required_flags = FLAG_VALID_CONSTANTS | FLAG_EXPOSURE_MATCHED | FLAG_VALID_RENDER_SETTINGS | FLAG_VALID_LIGHTING
    all_valid = all((r["viewFlags"] & required_flags) == required_flags for r in selected)
    covered = (
        gap < 100
        and len(selected) >= 3
        and len(scenes) == len(set(scenes))
        and len(scenes) == (2 if handoff else 1)
        and all_valid
    )
    summary = dict(
        samples=len(selected),
        scenes=scenes,
        maxViewGapMs=round(gap, 2),
        allFlagsValid=all_valid,
        covered=covered,
    )
    if selected:
        summary["state"] = {key: _canonical_mode([r[key] for r in selected]) for key in STATE_KEYS}
    return summary


def diff_states(before_summary, held_summary):
    before_state = before_summary.get("state", {})
    held_state = held_summary.get("state", {})
    changes = {}
    unchanged = []
    for key in STATE_KEYS:
        if key not in before_state or key not in held_state:
            continue
        b_val = before_state[key]["value"]
        h_val = held_state[key]["value"]
        if b_val == h_val:
            unchanged.append(key)
        elif isinstance(b_val, list) and isinstance(h_val, list) and len(b_val) == len(h_val):
            slot_diffs = [
                dict(index=i, before=bv, held=hv)
                for i, (bv, hv) in enumerate(zip(b_val, h_val))
                if bv != hv
            ]
            changes[key] = dict(changedIndices=slot_diffs, beforeSamples=before_state[key]["samples"],
                                heldSamples=held_state[key]["samples"])
        else:
            changes[key] = dict(before=b_val, held=h_val,
                                beforeDistinct=before_state[key]["distinct"],
                                heldDistinct=held_state[key]["distinct"])
    return dict(changed=changes, unchanged=unchanged)


def validate_fixture(session, result):
    required = {"OSFDockedRoom.esm", "Floor.nif", "RoomObserver.dll", "RoomRenderState.dll"}
    extras = set(result["hashes"].keys()) - required
    has_continuity = "RoomContinuity.dll" in extras
    esm_extras = extras - {"RoomContinuity.dll", "RoomCompanion.dll"}
    if (
        session["mode"] != "isolated"
        or result["runtime"] != "1.16.244.0"
        or not required.issubset(result["hashes"].keys())
        or len(esm_extras) > 1
        or (has_continuity and not esm_extras.issubset({"OSFAirlockLightParity.esm", "OSFAirlockEnvelopeParity.esm", "OSFAirlockTrueDeckParity.esm"}) or (has_continuity and not esm_extras))
        or not esm_extras.issubset({
            "OSFChamberTonemap.esm",
            "OSFChamberSpaceCube.esm",
            "OSFChamberReflectionProbe.esm",
            "OSFChamberCombined.esm",
            "OSFChamberCombined5k.esm",
            "OSFAirlockVolumeParity.esm",
            "OSFAirlockLightParity.esm",
            "OSFAirlockEnvelopeParity.esm",
            "OSFAirlockTrueDeckParity.esm",
        })
    ):
        raise ValueError(
            "expected the private EV4 Flush, ChamberTonemap, ChamberSpaceCube, "
            "ChamberReflectionProbe, ChamberCombined, ChamberCombined5k, "
            "AirlockVolumeParity or AirlockLightParity film with RoomRenderState"
        )


def inspect(folder):
    session = read_json(folder / "session.json")
    validate_fixture(session, read_json(folder / "result.json"))
    rows = decode((folder / "render-state.bin").read_bytes(), session["pid"])
    film = inspect_run(folder)
    report = dict(run=folder.name, totalSamples=len(rows), entries={})
    for side, data in film["entries"].items():
        _, ticks = read_video(folder / f"crossing-{side}")
        peak = ticks[data["room"]["frame"]]
        start = ticks[0] + round(data["entry"]["seconds"] * 1e7)
        before = summarize_window(rows, peak - 5_000_000, peak - 1_000_000)
        held = summarize_window(rows, peak + 5_000_000, peak + 10_000_000)
        crossing = summarize_window(rows, peak - 5_000_000, peak + 10_000_000, handoff=True)
        crossing["covered"] &= crossing["scenes"] == before["scenes"] + held["scenes"]
        in_clip = [r for r in rows if ticks[0] <= r["tick"] <= ticks[-1]]
        periods = []
        for (scene, lh, tm, lut_n, lcnt), grp in groupby(
            in_clip,
            key=lambda r: (r["scene"], r["lightingHandle"], r["tonemap"]["operator"], len(r["lut"]), r["lights"]["count"]),
        ):
            grp_list = list(grp)
            periods.append(dict(
                firstMs=round((grp_list[0]["tick"] - peak) / 10000, 2),
                lastMs=round((grp_list[-1]["tick"] - peak) / 10000, 2),
                samples=len(grp_list),
                scene=scene,
                lightingHandle=lh,
                tonemap=tm,
                lutSlots=lut_n,
                lightCount=lcnt,
            ))
        report["entries"][side] = dict(
            origin=data["origin"],
            frame=data["room"]["frame"],
            peakQpc100ns=peak,
            peakAfterTransferMs=round((peak - start) / 10000, 2),
            videoCovered=data["entryCovered"],
            before=before,
            crossing=crossing,
            held=held,
            diff=diff_states(before, held),
            periods=periods,
        )
    report["covered"] = all(
        v["videoCovered"] and all(v[k]["covered"] for k in ("before", "crossing", "held"))
        for v in report["entries"].values()
    )
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    args = parser.parse_args()
    try:
        report = inspect(args.run)
        print(json.dumps(report, indent=2, allow_nan=False))
    except (ValueError, OSError, KeyError, IndexError) as exc:
        parser.error(str(exc))
    if not report["covered"]:
        raise SystemExit(2)
