"""Read-only chamber entry diagnostics for private docked films. No change to scoring."""

import argparse
import heapq
import json
import sys
from pathlib import Path

import numpy as np

from score_transition_room import center, check_dock, frames, read_json, read_video, review_clip


# Fixed screen regions in both directions (left, top, right, bottom). Avoid
# the compass, reticle, window and the light strip near the lower right.
REGIONS = {
    "ceiling": (.42, .10, .58, .21),
    "leftVent": (.22, .26, .30, .40),
    "rightVent": (.69, .26, .80, .40),
    "door": (.40, .47, .47, .72),
}
GRAY = np.array([.114, .587, .299], np.float32)


def tone_error_bound(before, room):
    """Lower bound on mean absolute error after a nondecreasing grayscale correction.

    Sort by room intensity and fit the endpoint values in that order by
    L1 isotonic regression. Each inversion pools a high value with a low
    one. Allowing tied inputs to split in target order favors the fit.
    """
    target = before.ravel()
    order = np.lexsort((target, room.ravel()))
    heap = []
    cost = 0.0
    for level in target[order].tolist():
        heapq.heappush(heap, -level)
        if -heap[0] > level:
            cost += -heapq.heapreplace(heap, -level) - level
    return cost / len(target)


def pair(before, room):
    delta = room - before
    return dict(meanChange=round(float(delta.mean()), 2),
                absoluteChange=round(float(np.abs(delta).mean()), 2),
                brighterPercent=round(100 * float((delta >= 10).mean()), 2),
                darkerPercent=round(100 * float((delta <= -10).mean()), 2),
                toneErrorBound=round(tone_error_bound(before, room), 2))


def regions(frame):
    h, w = frame.shape[:2]
    areas = {}
    for name, (left, top, right, bottom) in REGIONS.items():
        patch = frame[int(top*h):int(bottom*h), int(left*w):int(right*w), :3]
        if not patch.size:
            raise ValueError("film too small for the selected areas")
        areas[name] = round(float((patch.astype(np.float32) @ GRAY).mean()), 2)
    return areas


def measure(pictures, ticks, entry, exit_event):
    """Compare the peak entry step with the same fixed view later in the chamber."""
    peak = entry["changeFrame"]
    if not 0 < peak < exit_event["frame"] < len(ticks):
        raise ValueError("missing entry or exit frames")
    ms = (np.array(ticks) - ticks[peak]) / 10000
    stop = ms[exit_event["frame"]] - 250
    if stop <= 1000:
        raise ValueError("missing chamber hold")
    samples = []
    for i, frame in enumerate(pictures):
        if i != peak - 1 and not -500 <= ms[i] < stop:
            continue
        # Same crop, stride and grayscale conversion as review_clip.
        gray = center(frame)[::3, ::3, :3].astype(np.float32) @ GRAY
        samples.append((i, gray, regions(frame)))
    indices = [i for i, _, _ in samples]
    if peak not in indices or peak - 1 not in indices:
        raise ValueError("incomplete entry samples")
    k = indices.index(peak)
    before, room = samples[k-1][1], samples[k][1]
    change = pair(before, room)
    if change["absoluteChange"] != entry["largestChange"]:
        raise ValueError("entry frames disagree with the film scorer")
    late = [row for row in samples if 500 <= ms[row[0]] <= 1000]
    if len(late) < 3:
        raise ValueError("missing chamber hold")
    timeline = []
    for j, (i, gray, areas) in enumerate(samples):
        step = float(np.abs(gray - samples[j-1][1]).mean()) if j else None
        timeline.append(dict(frame=i, ms=round(float(ms[i]), 2), mean=round(float(gray.mean()), 2),
                             step=round(step, 2) if j else None, regions=areas))
    settled = np.median(np.stack([gray for _, gray, _ in late]), axis=0)
    return dict(entry=entry, peakGapMs=round(float(-ms[peak-1]), 2),
                peakAfterTransferMs=round(float(ticks[peak] - ticks[0]) / 10000 - entry["seconds"] * 1000, 1),
                before=timeline[k-1], room=timeline[k], change=change,
                holdFrames=len(late), heldChange=pair(before, settled),
                heldRegions={name: round(float(np.median([row[name] for _, _, row in late])), 2)
                             for name in REGIONS},
                heldVsRoom=round(float(np.abs(settled - room).mean()), 2),
                timeline=timeline)


def inspect_run(folder):
    result = read_json(folder / "result.json")
    log = (folder / "logs/RoomObserver.log").read_text("utf-8-sig")
    if result["scenario"] != "DockedTransitionRoom":
        raise ValueError("expected a docked film")
    dock = check_dock(result, log)
    if not dock["confirmed"] or dock["loadingOrFade"]:
        raise ValueError("need the four native transfers without loading or fade")
    moves = [line for line in log.splitlines() if "[Room] PositionPlayer from=" in line]
    if len(moves) != 4:
        raise ValueError("unexpected transfer count")
    entries = {}
    for side, start, sign in (("A", 0, 1), ("B", 2, -1)):
        origin = dock["path"][start]
        first, second = (result["stages"][f"walk-{side}-{phase}"]["observer"] for phase in ("threshold", "room"))
        if first["cell"] != origin or second["cell"] != dock["path"][1] or first[side]["inside"] != 1:
            raise ValueError(f"wrong entry observations for {side}")
        clip = folder / f"crossing-{side}"
        # Reject a duplicate or swapped clip, even if it contains two transfers.
        review = review_clip(clip, "\n".join(moves[start:start+2]))
        if len(review["handoffs"]) != 2 or review["blankFrames"]:
            raise ValueError(f"missing transfer coverage or blank frame in {side}")
        shape, ticks = read_video(clip)
        entry, exit_event = review["handoffs"]
        metrics = measure(frames(clip, shape), ticks, entry, exit_event)
        position = {axis: round((float(second[axis]) - float(first[axis]) + (2*sign if axis == "y" else 0))*1000, 3)
                    for axis in "xyz"}
        entries[side] = dict(origin=origin, localPositionDeltaMm=position, frameCount=shape[0],
                             entryCovered=entry["maxGapMs"] < 100, **metrics)
    return dict(run=folder.name, hashes=result["hashes"], regions=REGIONS, entries=entries)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    args = parser.parse_args()
    try:
        report = inspect_run(args.run)
        print(json.dumps(report, indent=2, allow_nan=False))
    except (ValueError, KeyError, TypeError, OSError) as exc:
        parser.error(str(exc))
    if not all(row["entryCovered"] for row in report["entries"].values()):
        sys.exit(2)
