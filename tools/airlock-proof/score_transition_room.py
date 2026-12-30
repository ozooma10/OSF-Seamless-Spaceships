"""Compare each chamber view across entry and inspect the two on-foot recordings."""

import argparse
import json
import math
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


def endpoint_detail(folder):
    """Reject the star field seen with both exterior models still loaded."""
    edges = {}
    for name in ("walk-A-clear", "walk-B-clear", "settled-ship"):
        path = folder / f"{name}.png"
        if not path.exists():
            continue
        with Image.open(path) as source:
            gray = center(np.asarray(source.convert("L").resize((540, 226)), np.float32))
        edges[name] = round(float((np.abs(np.diff(gray, axis=1)) > 16).mean()), 4)
    # The two fixed corridors measured 8–14% in the test shots. The star
    # field measured below 0.1% even with a planet in view. This only checks
    # for missing detail. A detailed view can still be the wrong interior.
    return dict(edgeFractions=edges, passed=len(edges) == 3 and min(edges.values()) >= .02)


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


def dock_window(result, walk):
    """Keep the last docked reading separate from the requested undock."""
    rows = [dict(re.findall(r"(\w+)=(\S+)", line)) for line in walk.splitlines() if "[Dock] home=" in line]
    if "undockAfter" not in result:
        return rows, False if any("tick" in row for row in rows) else None
    cutoff = str(result["undockAfter"])
    index = next((i for i, row in enumerate(rows) if row.get("tick") == cutoff), None)
    if index is None or not result.get("dockStates") or rows[index] != result["dockStates"][-1]:
        return [], False
    berth, after = result["berth"], result.get("undocked")
    released = (after in rows[index + 1:] and int(after.get("tick", 0)) > int(cutoff)
                and after["cell"] == berth["ship"]["port"] and after["home"] == after["owner"] == berth["home"]
                and after["inSpace"] == "true" and after["docked"] == "false" and after["partner"] == "00000000"
                and after["linkA"] == after["linkB"] == "00000000")
    return rows[:index + 1], released


def placement(control, endpoints):
    """Compare each exterior to its pose after crossing through the original doors."""
    offsets, turns = [], []
    for row in endpoints:
        target = control.get(row["cell"], {})
        for field in ("shipPose", "stationPose"):
            if field not in row or field not in target:
                return None
            try:
                before, after = (list(map(float, r[field].split(","))) for r in (target, row))
            except ValueError:
                return {"matched": False}
            if len(before) != 6 or len(after) != 6 or not all(map(math.isfinite, before + after)):
                return {"matched": False}
            offsets.append(math.dist(before[:3], after[:3]))
            turns.extend(abs(math.remainder(a - b, math.tau)) for a, b in zip(before[3:], after[3:]))
    if not offsets:
        return None
    return dict(maxMeters=round(max(offsets), 5), maxRadians=round(max(turns), 6),
                matched=max(offsets) < .01 and max(turns) < .001)


def check_dock(result, log):
    berth = result["berth"]
    rows = result.get("dockStates", [])
    ship, station = berth["ship"]["port"], berth["station"]["port"]
    room = result["stages"]["walk-A-start"]["observer"]["A"]["transition"]
    path = [ship, room, station, room, ship]
    owners = [berth["home"], "00000000", "00012894", "00000000", berth["home"]]
    moves = re.findall(r"PositionPlayer from=(\w+) .*?returned=true to=(\w+) z=", log)
    walk = log.rpartition("[Dock] mounted=")[2]
    samples, released = dock_window(result, walk)
    # The occupied vessel can change parent when the player boards. Compare
    # both actual parents with a direct boarding of the same pair of ships.
    control = {r["cell"]: r for r in result.get("control", {}).values()}
    docked = bool(samples) and all(row["home"] == berth["home"] and row["partner"] == "00012894"
                                   and row["inSpace"] == row["docked"] == "true" and row["landed"] == "false"
                                   and row["galaxy"] == berth["orbit"] for row in samples)
    links = bool(samples) and all(row.get("linkA") == berth["station"]["ref"] and row.get("linkB") == berth["ship"]["ref"]
                                  for row in samples)
    endpoints = [row for row in rows if row["cell"] != room]
    aboard = [row for row in samples if row["cell"] in control]
    poses = placement(control, aboard)
    exterior = (all(row.get("station3D") == row.get("home3D") == "true" for row in aboard)
                if any("station3D" in row for row in aboard) else None)
    same = (len(control) == 2 and [row["cell"] for row in endpoints] == [ship, station, ship]
            and all(row["cell"] in control and all(row[k] == control[row["cell"]][k]
                    for k in ("owner", "parent", "stationParent", "space", "attached", "partner", "docked")) for row in endpoints))
    route = moves == list(zip(path, path[1:]))
    ownership = [row["cell"] for row in rows] == path and [row["owner"] for row in rows] == owners
    return dict(path=path, confirmed=route, samples=len(samples), docked=docked, matchesStock=same and ownership,
                originalDoorsLinked=links, undockedOnRequest=released, galaxy=berth["orbit"],
                placement=poses, exteriorsLoaded=exterior, markerKept=walk.count("Kept occupied docking marker"),
                attachedInRoom=[r["attached"] == "true" for r in rows if r["cell"] == room],
                liningHeld=walk.count("Held chamber lining"), guardedTransfers=walk.count("Prevented "),
                loadingOrFade=bool(re.search(r"\[Room\] cell=.*(?:loading=1|fader=1)", walk)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    args = parser.parse_args()
    folder = args.run
    result = read_json(folder / "result.json")
    log = (folder / "logs/RoomObserver.log").read_text("utf-8-sig")
    docked = result["scenario"] == "DockedTransitionRoom"
    phases = ("walk-A", "walk-B") if docked else ("A", "B", "walk-A", "walk-B")
    views = {phase: compare(folder, phase) for phase in phases if (folder / f"{phase}-room.png").exists()}
    clips = {}
    for side in ("A", "B"):
        clip = folder / f"crossing-{side}"
        if (clip / "recording.json").exists():
            clips[side] = review_clip(clip, log)
    passed = (result["outcome"] == "passed" and result["temporaryCleanup"]["status"] == "removed"
              and len(views) == len(phases) and all(v["matched"] for v in views.values()) and len(clips) == 2
              and all(c["covered"] and c["stable"] and not c["blankFrames"] for c in clips.values()))
    report = dict(passed=passed, height=result.get("floorRange"), views=views, clips=clips)
    if docked:
        dock = check_dock(result, log) if "walk-A-start" in result.get("stages", {}) else {}
        report["dock"] = dock
        report["endpointDetail"] = endpoint_detail(folder)
        report["passed"] = (passed and dock.get("confirmed", False) and dock["docked"] and dock["matchesStock"]
                            and report["endpointDetail"]["passed"]
                            and dock["undockedOnRequest"] is True and dock["exteriorsLoaded"] is True
                            and dock["placement"] is not None and dock["placement"]["matched"]
                            and dock["originalDoorsLinked"] and not dock["loadingOrFade"] and not dock["guardedTransfers"])
    summary = json.dumps(report, indent=2)
    print(summary)
    (folder / "visibility.json").write_text(summary + "\n", encoding="utf-8")
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
