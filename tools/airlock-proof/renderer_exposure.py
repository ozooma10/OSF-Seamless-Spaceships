"""Align the private RoomExposure samples with the two unmodified films."""

import argparse
import json
import math
import struct
from collections import Counter
from itertools import groupby
from pathlib import Path

from entry_exposure import inspect_run
from score_transition_room import read_json, read_video


HEADER = struct.Struct("<IIQ")
SAMPLE = struct.Struct("<Q4I8f")
STAGES = (None, "cell", "base", "push", "fixed", "camera", "view")
MODES = ("auto", "fixed", "camera")


def decode(raw, pid):
    if len(raw) < HEADER.size:
        raise ValueError("missing trace header")
    count, owner, hz = HEADER.unpack_from(raw)
    if owner != pid or not hz or not 0 < count <= 262144 or len(raw) != HEADER.size + SAMPLE.size * count:
        raise ValueError("wrong trace owner, clock or size")
    rows = []
    for tick, thread, stage, key, mode, *values in SAMPLE.iter_unpack(raw[HEADER.size:]):
        if not tick or not thread or not 0 < stage < len(STAGES):
            raise ValueError("incomplete trace record")
        rows.append((round(tick * 10_000_000 / hz), thread, STAGES[stage], key, mode, values))
    return sorted(rows, key=lambda row: row[0])


def view_samples(rows):
    """Match each branch to the published block on the same rendering thread."""
    pending = {}
    for tick, thread, stage, key, _, values in rows:
        if stage in ("camera", "fixed"):
            pending[thread] = (tick, stage, values[:3])
        elif stage == "view":
            branch = pending.pop(thread, None)
            multiplier = values[1]
            mode, ev = "unknown", None
            if branch is None and multiplier == 0:
                mode = "auto"
            elif branch:
                start, name, (base, exponent, power) = branch
                if (0 <= tick - start < 1_000_000 and base == 2 and math.isfinite(exponent)
                        and -100 < exponent < 100 and math.isclose(power, 2 ** exponent, rel_tol=1e-5)
                        and math.isclose(multiplier, (5 / 6) / power, rel_tol=1e-5)):
                    mode, ev = name, round(exponent, 6)
            yield tick, f"{key:08X}", mode, ev, multiplier


def interval(rows, views, start, end, *, handoff=False):
    selected = [v for v in views if start <= v[0] <= end]
    stamps = [start, *(v[0] for v in selected), end]
    gap = max(b - a for a, b in zip(stamps, stamps[1:])) / 10000
    counts = Counter((scene, mode, ev, round(factor, 8)) for _, scene, mode, ev, factor in selected)
    series = [dict(scene=s, mode=m, ev=e, multiplier=f, samples=n) for (s, m, e, f), n in counts.items()]
    # The renderer can switch view keys within one video frame. Require a
    # single contiguous run per scene and reject interleaved or extra views.
    scenes = [scene for scene, _ in groupby(v[1] for v in selected)]
    result = dict(views=series, scenes=scenes, maxViewGapMs=round(gap, 2))
    for layer in ("base", "push"):
        states = Counter((mode, round(values[0], 6)) for tick, _, stage, _, mode, values in rows
                         if start <= tick <= end and stage == layer)
        result[layer] = [dict(mode=MODES[m] if m < len(MODES) else "unknown", fixedValue=v, samples=n)
                         for (m, v), n in states.items()]
    result["covered"] = (gap < 100 and len(selected) >= 3 and len(scenes) == len(set(scenes))
                         and len(scenes) == (2 if handoff else 1)
                         and all(v[2] != "unknown" for v in selected)
                         and bool(result["base"] and result["push"]))
    return result


def spans(samples, peak):
    for state, group in groupby(samples, key=lambda r: r[1]):
        stamps = [r[0] for r in group]
        yield dict(firstMs=round((stamps[0] - peak) / 10000, 2),
                   lastMs=round((stamps[-1] - peak) / 10000, 2), samples=len(stamps), **state)


def validate_fixture(session, result):
    # EV4 is the original Flush master. EV2 adds just the chamber override.
    required = {"OSFDockedRoom.esm", "Floor.nif", "RoomObserver.dll", "RoomExposure.dll"}
    if (session["mode"] != "isolated" or result["runtime"] != "1.16.244.0"
            or result["hashes"].keys() - {"OSFChamberEV2.esm"} != required):
        raise ValueError("expected the private EV4 or EV2 film with RoomExposure")


def inspect(folder):
    session = read_json(folder / "session.json")
    validate_fixture(session, read_json(folder / "result.json"))
    rows = decode((folder / "exposure.bin").read_bytes(), session["pid"])
    views = list(view_samples(rows))
    film = inspect_run(folder)
    report = dict(run=folder.name, counts=Counter(r[2] for r in rows), entries={})
    for side, data in film["entries"].items():
        _, ticks = read_video(folder / f"crossing-{side}")
        peak = ticks[data["room"]["frame"]]
        start = ticks[0] + round(data["entry"]["seconds"] * 1e7)
        cells = [(t, dict(cell=f"{key:08X}", imageSpace=f"{form:08X}", fixedValue=v[0], modeIndex=v[1]))
                 for t, _, stage, key, form, v in rows if stage == "cell" and ticks[0] <= t <= ticks[-1]]
        outputs = [(t, dict(scene=s, mode=m, ev=e, multiplier=f))
                   for t, s, m, e, f in views if ticks[0] <= t <= ticks[-1]]
        # Include the entire gap between the last endpoint and the first
        # chamber sample, even when that straddles the shorter windows.
        before = interval(rows, views, peak - 5_000_000, peak - 1_000_000)
        held = interval(rows, views, peak + 5_000_000, peak + 10_000_000)
        crossing = interval(rows, views, peak - 5_000_000, peak + 10_000_000, handoff=True)
        crossing["covered"] &= crossing["scenes"] == before["scenes"] + held["scenes"]
        report["entries"][side] = dict(
            origin=data["origin"], frame=data["room"]["frame"], peakQpc100ns=peak,
            peakAfterTransferMs=round((peak - start) / 10000, 2), videoCovered=data["entryCovered"],
            cells=list(spans(cells, peak)), before=before, crossing=crossing, held=held,
            periods=list(spans(outputs, peak)),
            timeline=[dict(ms=round((t - peak) / 10000, 2), **v) for t, v in outputs])
    report["covered"] = all(v["videoCovered"] and all(v[k]["covered"] for k in ("before", "crossing", "held"))
                            for v in report["entries"].values())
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
