"""Compare each chamber view across entry and inspect the two on-foot recordings."""

import argparse
import json
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

# The sibling recorder's reader also supports its lossless delta archives.
sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "OSF Seamless/tools/profiling"))
from flight import frames, read_video


def read_json(path):
    return json.loads(path.read_text("utf-8-sig"))


def center(pixels):
    # Keep the doorway, omit the compass and ammo counter at the sides.
    h, w = pixels.shape[:2]
    return pixels[int(.09*h):int(.90*h), int(.19*w):int(.81*w)]


def compare(folder, phase):
    def picture(name):
        with Image.open(folder / f"{phase}-{name}.png") as source:
            return center(np.asarray(source.convert("L"), np.float32))

    before, after = picture("threshold"), picture("room")
    contrast = float(before.std())
    error = float(np.abs(after - before).mean())
    correlation = float(np.corrcoef(before.ravel(), after.ravel())[0, 1]) if contrast and after.std() else 0
    return dict(contrast=round(contrast, 2), meanError=round(error, 2), correlation=round(correlation, 4),
                matched=contrast >= 4 and error < 10 and correlation > .90)


def review_clip(folder, log):
    shape, ticks = read_video(folder)
    clock = read_json(folder / "clock.json")
    # Game log time is local time of day. Use the same-session QPC anchor for
    # each clip, wrapping across midnight. Allow for clock precision and lag.
    times = (np.array(ticks) - clock["ticks100ns"]) / 10000
    if len(times) < 2 or np.any(np.diff(times) <= 0):
        raise ValueError(f"Missing or out-of-order frame times in {folder}")
    swaps = []
    for hour, minute, second in re.findall(r"^\[(\d+):(\d+):([\d.]+)\].*\[Room\] PositionPlayer from=", log, re.M):
        seconds = int(hour)*3600 + int(minute)*60 + float(second) - clock["secondsOfDay"]
        at = ((seconds + 43200) % 86400 - 43200) * 1000
        if times[0] <= at - 250 and at + 250 <= times[-1]:
            swaps.append(at)

    blank, changes = [], []
    previous = None
    for i, picture in enumerate(frames(folder, shape)):
        bgr = center(picture)[::3, ::3, :3].astype(np.float32)
        gray = bgr @ np.array([.114, .587, .299], np.float32)
        if gray.std() < 4 or (gray <= 16).mean() > .98 or (gray >= 239).mean() > .98:
            blank.append(i)
        changes.append(float(np.abs(gray - previous).mean()) if previous is not None else 0)
        previous = gray
    if len(changes) != len(times):
        raise ValueError(f"Incomplete video in {folder}")
    handoffs = []
    for at in swaps:
        near = np.flatnonzero((times[1:] >= at - 250) & (times[:-1] <= at + 250)) + 1
        worst = max(near, key=changes.__getitem__)
        handoffs.append(dict(frame=int(np.searchsorted(times, at)), seconds=round((at-times[0])/1000, 3),
                             largestChange=round(changes[worst], 2),
                             changeFrame=int(worst), maxGapMs=round(float(np.diff(times)[near-1].max()), 2)))
    return dict(frames=len(times), blankFrames=blank, handoffs=handoffs, maxGapMs=round(float(np.diff(times).max()), 2),
                covered=len(swaps) == 2 and all(h["maxGapMs"] < 100 for h in handoffs),
                stable=len(swaps) == 2 and all(h["largestChange"] < 10 for h in handoffs))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    args = parser.parse_args()
    folder = args.run
    result = read_json(folder / "result.json")
    log = (folder / "logs/RoomObserver.log").read_text("utf-8-sig")
    views = {phase: compare(folder, phase) for phase in ("A", "B", "walk-A", "walk-B")}
    clips = {}
    for side in ("A", "B"):
        clip = folder / f"crossing-{side}"
        if clip.is_dir():
            clips[side] = review_clip(clip, log)
    passed = (result["outcome"] == "passed" and result["temporaryCleanup"]["status"] == "removed"
              and all(v["matched"] for v in views.values()) and len(clips) == 2
              and all(c["covered"] and c["stable"] and not c["blankFrames"] for c in clips.values()))
    report = dict(passed=passed, height=result.get("floorRange"), views=views, clips=clips)
    summary = json.dumps(report, indent=2)
    print(summary)
    (folder / "visibility.json").write_text(summary + "\n", encoding="utf-8")
    return 0 if passed else 1


if __name__ == "__main__":
    sys.exit(main())
