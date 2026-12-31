"""Compare each chamber view across entry and inspect the two on-foot recordings."""

import argparse
import json
import math
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image
from deck_height import check_deck

# The recorder checkout has two names across test machines.
for sibling in ("OSF Seamless", "OSF Seamless Transitions"):
    reader = Path(__file__).resolve().parents[3] / sibling / "tools/profiling"
    if (reader / "flight.py").is_file():
        sys.path.insert(0, str(reader))
        break
try:
    from flight import frames, read_video
except ModuleNotFoundError:
    def read_video(folder):
        video = json.loads((folder / "recording.json").read_text("utf-8-sig"))["video"]
        ticks = [json.loads(line)["qpc100ns"] for line in (folder / "video-frames.jsonl").read_text("utf-8-sig").splitlines()]
        return (len(ticks), video["height"], video["width"], 4), ticks

    def frames(folder, shape):
        return np.memmap(folder / "video.bgra", np.uint8, "r", shape=shape)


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
    home, ship = berth.get("home"), berth.get("ship", {}).get("port")
    released = (after in rows[index + 1:] and int(after.get("tick", 0)) > int(cutoff)
                and bool(home and ship) and after.get("cell") == ship and after.get("home") == after.get("owner") == home
                and after.get("inSpace") == "true" and after.get("docked") == "false" and after.get("partner") == "00000000"
                and after.get("linkA") == after.get("linkB") == "00000000")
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


def valid_id(value):
    return (isinstance(value, str) and value not in ("00000000", "FFFFFFFF")
            and re.fullmatch(r"[0-9A-F]{8}", value) is not None)


def dock_system(walk, origins, home, partner, attached, route):
    """Compare each pre-entry lookup with the native call made on that leg's exit."""
    order, captures, calls = [], [], []
    retained = "Retaining orbit for the chamber"
    for event, fields in re.findall(rf"\[(?:Dock|Room)\] (systemCapture|systemCall|{retained}|PositionPlayer)\b(.*)", walk):
        order.append(event)
        if event in ("systemCapture", "systemCall"):
            rows = captures if event == "systemCapture" else calls
            rows.append(dict(re.findall(r"(\w+)=(\S+)", fields)))

    def report(status):
        return dict(status=status, passed=status == "corrected", captures=captures, calls=calls,
                    retained=order.count(retained))

    if (any("status" in row and row["status"] != "ready" for row in captures)
            or any(row.get("status") not in (None, "observed", "corrected", "already-requested") for row in calls)):
        return report("rejected")
    # PositionPlayer logs on return, after orbit retention on entry or system selection on exit.
    expected = ["systemCapture", retained, "PositionPlayer", "systemCall", "PositionPlayer"] * 2
    if (len(order) < len(expected) or len(attached) < 2
            or any(not {"from", "home", "partner", "body", "system", "status"} <= row.keys() for row in captures)
            or any(not {"site", "vessel", "requested", "applied", "status"} <= row.keys() for row in calls)):
        return report("missing")
    if order != expected or not route or attached != [True, True]:
        return report("mismatch")
    system = captures[0]["system"]
    station, ship = calls
    if not all(map(valid_id, (home, partner, system, captures[0]["body"], captures[1]["body"], ship["requested"]))):
        return report("mismatch")
    for capture, origin in zip(captures, origins):
        if (capture["from"] != origin or capture["home"] != home or capture["partner"] != partner
                or capture["system"] != system):
            return report("mismatch")
    if (station["site"] != "BBB" or station["status"] != "observed" or station["vessel"] != partner
            or station["requested"] != system or station["applied"] != system
            or ship["vessel"] != home or ship["applied"] != system):
        return report("mismatch")
    native = (ship["site"], ship["status"]) in (("BBB", "observed"), ("35E", "already-requested"))
    if native and ship["requested"] == system:
        return report("unexercised")
    if ship["site"] == "35E" and ship["status"] == "corrected" and ship["requested"] != system:
        return report("corrected")
    return report("mismatch")


def check_dock(result, log):
    berth = result["berth"]
    rows = result.get("dockStates", [])
    direct = result.get("control", {})
    a, b = direct.get("A", {}), direct.get("B", {})
    # Before berth included the partner ID, direct boarding recorded the station's owner.
    home, partner = berth.get("home"), berth.get("partner", b.get("owner"))
    galaxy = berth.get("orbit")
    ship_port, station_port = berth.get("ship", {}), berth.get("station", {})
    ship, station = ship_port.get("port"), station_port.get("port")
    ship_door, station_door = ship_port.get("ref"), station_port.get("ref")
    room = result["stages"]["walk-A-start"]["observer"]["A"]["transition"]
    path = [ship, room, station, room, ship]
    moves = re.findall(r"PositionPlayer from=(\w+) .*?returned=true to=(\w+) z=", log)
    _, mounted, walk = log.rpartition("[Dock] mounted=")
    samples, released = dock_window(result, walk)
    observations = [a, b, *rows, *samples]
    docked = (bool(samples) and home != partner and all(map(valid_id, (home, partner, galaxy)))
              and all(row.get("home") == home and row.get("partner") == partner and row.get("galaxy") == galaxy
                      and row.get("inSpace") == row.get("docked") == "true" and row.get("landed") == "false"
                      for row in observations))
    links = (bool(samples) and ship_door != station_door and valid_id(ship_door) and valid_id(station_door)
             and all(row.get("linkA") == station_door and row.get("linkB") == ship_door for row in observations))

    # Each direct crossing puts the occupied vessel in GalaxyCell. In the
    # chamber both vessels must have their respective unoccupied parents.
    ship_parent, station_parent = b.get("parent"), a.get("stationParent")
    expected = {ship: (home, galaxy, station_parent), station: (partner, ship_parent, galaxy),
                room: ("00000000", ship_parent, station_parent)}
    same = (len(expected) == 3 and all(map(valid_id, expected))
            and all(valid_id(parent) and parent != galaxy for parent in (ship_parent, station_parent))
            and a.get("cell") == ship and b.get("cell") == station and [row.get("cell") for row in rows] == path
            and all((row.get("owner"), row.get("parent"), row.get("stationParent")) == expected.get(row.get("cell"))
                    and (row.get("cell") == room or row.get("space") == row.get("attached") == "true")
                    for row in observations))
    control = {ship: a, station: b}
    aboard = [row for row in samples if row.get("cell") in control]
    poses = placement(control, aboard)
    exterior = (all(row.get("station3D") == row.get("home3D") == "true" for row in aboard)
                if any("station3D" in row for row in aboard) else None)
    route = moves == list(zip(path, path[1:]))
    attached = [r.get("attached") == "true" for r in rows if r.get("cell") == room]
    system = dock_system(walk if mounted else "", (ship, station), home, partner, attached, route)
    return dict(path=path, confirmed=route, samples=len(samples), docked=docked, matchesStock=same,
                originalDoorsLinked=links, undockedOnRequest=released, galaxy=galaxy,
                placement=poses, exteriorsLoaded=exterior, markerKept=walk.count("Kept occupied docking marker"),
                attachedInRoom=attached, system=system,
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
        report["floorCheck"] = check_deck(result, log)
        dock = check_dock(result, log) if "walk-A-start" in result.get("stages", {}) else {}
        report["dock"] = dock
        report["endpointDetail"] = endpoint_detail(folder)
        report["passed"] = (passed and report["floorCheck"]["passed"]
                            and dock.get("confirmed", False) and dock["docked"] and dock["matchesStock"]
                            and report["endpointDetail"]["passed"]
                            and dock["undockedOnRequest"] is True and dock["exteriorsLoaded"] is True
                            and dock["placement"] is not None and dock["placement"]["matched"]
                            and dock["originalDoorsLinked"] and not dock["loadingOrFade"] and not dock["guardedTransfers"])
        # Older recordings have no system telemetry. Keep their original visual and docking checks.
        if dock and (dock["system"]["captures"] or dock["system"]["calls"]):
            report["passed"] = report["passed"] and dock["system"]["passed"]
    summary = json.dumps(report, indent=2)
    print(summary)
    (folder / "visibility.json").write_text(summary + "\n", encoding="utf-8")
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
