"""Rescore isolated ship runs without loading DLLs or touching a game."""
import argparse
import bisect
import collections
import hashlib
import json
import math
from pathlib import Path
import re
import statistics
import struct
import sys

KINDS = ("tick frame walk arrival scene approach landed_scan docked_scan hull open timer autosave "
         "menu hatch use_hatch clear_way clear_bay save_idle position_hook position_engine "
         "switch_interior finalize docked_probe exit_ready attach_loads exit_sleep game_wait "
         "move_to_switch move_to_paths move_to_loads move_to_camera move_to_end cell_queue "
         "pick held_door visual_boost").split()
BAY_STATES = {"openBay": 1, "closed": 2, "detached": 3}
STEADY = {"idle", "near", "far", "interior", "hold", "arrival", "docked", *BAY_STATES}
MOD = "OSF Seamless Spaceships"
LOG = "Seamless Spaceships.log"
EVENT = struct.Struct("<qII")
COMPLETE = re.compile(
    r"Transition #(\d+) COMPLETE landedExit=(\w+) totalMs=([\d.]+) moveIntMs=([\d.]+) "
    r"moveExtMs=([\d.]+) loadMenu=(\w+) fader=(\w+)")
SETTLED = re.compile(r"Transition #(\d+) SETTLED longestFrameMs=([\d.]+)")
APPROACH = re.compile(r"Approach PREMOUNT_OK kind=LandedHorizontalBay .*?dist=(\d+\.\d+)m attachMs=(\d+\.\d+)")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def summary(values):
    data = sorted(values)
    require(data and all(math.isfinite(v) and v >= 0 for v in data), "Missing or invalid samples")
    return dict(n=len(data), mean=round(statistics.fmean(data), 4),
                p50=round(statistics.median(data), 4),
                p95=round(data[math.ceil(.95 * len(data)) - 1], 4),
                p99=round(data[math.ceil(.99 * len(data)) - 1], 4), max=round(data[-1], 4))


def read_trace(path, observer=False):
    raw = path.read_bytes()
    count, = struct.unpack_from("<i", raw)
    require(0 < count <= 524288 and len(raw) == 64 + EVENT.size * count,
            f"Truncated or overflowed trace {path.name}")
    result = collections.defaultdict(list)
    for qpc, duration, kind in EVENT.iter_unpack(raw[64:]):
        require(qpc > 0 and kind < len(KINDS) and (kind == 0) == observer, "Invalid event")
        result[KINDS[kind]].append((qpc, duration))
    for entries in result.values():
        entries.sort()
    return result


def verify_workload(path, bench):
    # A checkout can use CRLF or LF. Check the raw bytes against the runner
    # receipt before normalizing line endings for cross-checkout comparisons.
    for filename, key in (("ShipRoute.ps1", "workload"), ("Test-ShipPerformance.ps1", "runner")):
        source = (path / filename).read_bytes()
        require(hashlib.sha256(source).hexdigest().upper() == bench[key], f"Changed capture source {filename}")
        if key == "workload":
            bench["scenario"] = hashlib.sha256(source.replace(b"\r\n", b"\n")).hexdigest()


def transitions(log, *, packaged=False):
    moves = COMPLETE.findall(log)
    settled = SETTLED.findall(log)
    ids = [str(n+1) for n in range(len(moves))]
    require([m[0] for m in moves] == ids, "Missing, duplicate or unordered completion records")
    # The shipping DLL writes COMPLETE at Info. SETTLED and the approach details are Debug.
    require([m[0] for m in settled] == ([] if packaged else ids), "Unexpected or missing settling records")
    return [dict(id=int(n), exit=exit_flag == "true", totalMs=float(total), insideMs=float(inside),
                 outsideMs=float(outside), settleMs=None if packaged else float(settled[i][1]),
                 loading=menu != "false" or fade != "false")
            for i, (n, exit_flag, total, inside, outside, menu, fade) in enumerate(moves)]


def packaged_target(bench):
    # An explicit pinned target distinguishes the shipping DLL from the normal
    # debug-logging DLL, which also runs under -Mode Release.
    return bench["mode"] == "Release" and bench["build"].get("target") == "release"


def verify_input(events, bench):
    holds = {}
    active = None
    released = False
    client = None
    for event in events:
        kind, name, data = event["kind"], event["name"], event["data"]
        if kind == "input" and data.get("clientWidth") and data.get("clientHeight"):
            size = [data["clientWidth"], data["clientHeight"]]
            if client is None and name == "status":
                client = size
            require(client == size, f"Game client changed from {client} to {size}")
        if kind == "start" and bench["route"] == "Ladder" and name in ("board", "exit"):
            active = (name, data["round"])
        elif kind == "window" and active:
            require(active == (name, data["round"]) and active in holds, "Missing ladder input")
            active = None
        elif kind == "input" and name == "key":
            require(active and data["vk"] == (87 if active[0] == "board" else 83) and
                    data["holdMs"] == 700 and data["ok"] and data["released"] and not data["keyDownAfter"] and
                    data["foreground"] and data["foregroundPid"] == data["pid"] == bench["session"],
                    "Unconfirmed ladder input or release")
            holds[active] = holds.get(active, 0) + 1
            released = False
        elif kind == "input" and name == "release":
            released = (data["ok"] and data["released"] and data["ownedHeldInputs"] == 0 and
                        data["pid"] == bench["session"])
            require(client and client == [data["clientWidth"], data["clientHeight"]], "Missing game client bounds")
            bench["clientPx"] = client
    require(released, "Missing final input cleanup")
    if holds:
        bench["holds"] = {f"{name}.{i}": count for (name, i), count in holds.items()}


def capture_windows(events, bench):
    windows = [e for e in events if e["kind"] == "window"]
    expected = [("idle", 0), ("far", 0), ("approach", 0), ("near", 0), ("depart", 0), ("approach", 1)]
    if bench["route"] in ("Hatch", "Ladder"):
        for i in range(1, bench["rounds"]+1):
            expected.append(("board", i))
            if i == 1:
                expected.append(("interior", 0))
            expected.append(("exit", i))
        if bench["route"] == "Ladder":
            expected.append(("depart", 1))
    elif bench["route"] == "Bay":
        for i in range(1, bench["rounds"]+1):
            if i > 1:
                expected.append(("approach", i))
            expected.extend((name, i) for name in ("open", "hold", "board", "arrival", "exit", "depart"))
    elif bench["route"] == "Dock":
        expected = [("idle", 0), ("docked", 0)]
        for i in range(1, bench["rounds"]+1):
            expected.extend([("station", i), ("return", i)])
    elif bench["route"] == "Residency":
        expected = [("idle", 0)]
        order = ["closed", "detached"] if bench.get("closedOnly") else list(BAY_STATES)
        for i in range(bench["rounds"]):
            direction = 1 if i < len(order) else -1
            expected.extend((order[(i + direction*j) % len(order)], i+1) for j in range(len(order)))
    else:
        raise ValueError("Unknown route")
    for kind in ("start", "window"):
        require([(e["name"], e["data"]["round"]) for e in events if e["kind"] == kind] == expected,
                f"Incomplete {kind} sequence")
    starts = [e for e in events if e["kind"] == "start"]
    require(all(start["data"]["before"] == end["data"]["before"] for start, end in zip(starts, windows)),
            "Broken start marker")
    return windows


def verify_bay_crossings(windows, ship):
    """Verify the player stayed outside until walking across and returned to the same bay."""
    inside = ship["cell"]
    outside = next((w["data"]["before"]["cell"] for w in windows if w["name"] == "open"), None)
    require(outside and inside and outside != inside, "Bay did not open from outside")
    expected = {"open": (outside, outside), "hold": (outside, outside), "board": (outside, inside),
                "arrival": (inside, inside), "exit": (inside, outside)}
    for w in windows:
        name, d = w["name"], w["data"]
        if name in expected:
            cells = d["before"]["cell"], d["after"]["cell"]
            require(cells == expected[name], f"Wrong bay cells during {name}.{d['round']}")


def score_window(window, ticks, scopes, frequency):
    name = window["name"]
    row = window["data"]
    before, after = row["before"], row["after"]
    start, end = before["qpc"], after["qpc"]
    seconds = (end - start) / frequency
    require(seconds > 0 and after["tick"] > before["tick"], f"No progress in {name}")
    i, j = bisect.bisect_left(ticks, start), bisect.bisect_right(ticks, end)
    require(i > 0 and j < len(ticks) and j-i >= 40, f"Missing tick coverage in {name}")
    intervals = [(b-a) * 1000/frequency for a, b in zip(ticks[i:j-1], ticks[i+1:j])]
    require(min(intervals) > 0, "Non-increasing tick timestamps")
    require(ticks[i] - start < frequency and end - ticks[j-1] < frequency, "Incomplete tick bounds")
    metrics = {"tickMs": summary(intervals),
               "over50": sum(t > 50 for t in intervals), "over100": sum(t > 100 for t in intervals),
               "cores": round((after["cpuMs"]-before["cpuMs"])/(1000*seconds), 3),
               "privateMiB": round(after["privateBytes"]/2**20, 1),
               "residentMiB": round(after["workingSet"]/2**20, 1),
               "seconds": round(seconds, 3)}
    if scopes:
        us = {}
        for kind, samples in scopes.items():
            first = bisect.bisect_left(samples, (start,))
            last = bisect.bisect_left(samples, (end,))
            if last > first:
                us[kind] = summary([duration * 1e6 / frequency for _, duration in samples[first:last]])
        require(us.get("frame", {}).get("n", 0) >= 30, f"No OnFrame coverage in {name}")
        metrics["us"] = us
    return metrics


def check_bay_window(name, data, samples, gpu, frequency):
    start, end = data["before"]["qpc"], data["after"]["qpc"]
    i, j = bisect.bisect_left(samples, (start,)), bisect.bisect_left(samples, (end+1,))
    require(j > i and all(state == BAY_STATES[name] for _, state in samples[i:j]),
            f"Wrong door, interior or camera state during {name}")
    before, after = gpu["before"], gpu["after"]
    require(before["qpc"] <= start < end <= after["qpc"], "GPU sample does not span the window")
    elapsed = (after["qpc"] - before["qpc"]) / frequency
    active = max((value - before["engines"][key] for key, value in after["engines"].items()
                  if key in before["engines"]), default=0)
    require(active > 0 and after["dedicatedBytes"] > 0, "No per-process GPU readings")
    return dict(gpu3dPct=round(active / (100000 * elapsed), 2),
                dedicatedMiB=round(after["dedicatedBytes"] / 2**20, 1))


def bay_switch_gaps(samples, frequency):
    # A quick attach request can leave expensive work to later updates.
    # Measure the worst gap around a change the observer actually saw.
    gaps = collections.defaultdict(list)
    switches = {(2, 3): "detach", (3, 2): "remount"}
    for (_, prev), (stamp, state) in zip(samples, samples[1:]):
        action = switches.get((prev, state))
        if action:
            i = max(0, bisect.bisect_left(samples, (stamp - frequency/4,)) - 1)
            j = bisect.bisect_left(samples, (stamp + frequency/4,))
            peak = max(samples[k][0] - samples[k-1][0] for k in range(i+1, j))
            gaps[action + ".peakGapMs"].append(1000*peak/frequency)
    return {key: summary(values) for key, values in gaps.items()}


def read_presents(path, bench):
    raw = (path / "frames.bin").read_bytes()
    magic, pid, ready, count, errors, _, created, _, hz, _ = struct.unpack_from("<8Iqq", raw)
    require(magic == 0x31524650 and pid == bench["session"] and ready == created == 1 and
            not errors and hz == bench["frequency"] and 0 < count <= 65536, "Invalid frame probe")
    stamps = []
    for start, stop, _, _, _, hr in struct.iter_unpack("<qqIIIi", raw[48:48+32*count]):
        require(stop >= start > 0 and hr >= 0 and (not stamps or stamps[-1] < start), "Bad present")
        stamps.append(start)
    require(len(stamps) == count, "Missing presents")
    return stamps


def intervals(stamps, start, end, hz):
    # Include intervals straddling a phase boundary so a hitch there cannot disappear.
    i = bisect.bisect_right(stamps, start) - 1
    j = bisect.bisect_left(stamps, end)
    require(0 <= i < j < len(stamps), "Trace did not span the measurement")
    gaps = [(stamps[k+1] - stamps[k])*1000/hz for k in range(i, j)]
    return dict(**summary(gaps), over33=sum(g > 1000/30 for g in gaps), over50=sum(g > 50 for g in gaps))


def course_samples(series, start, end):
    points = [(stamp, ((bits >> 18)-8192)/100, (((bits >> 4) & 16383)-8192)/100, bits & 15)
              for stamp, bits in series if start <= stamp <= end]
    require(len(points) > 10 and all(state in {1, 2, 3, 4, 7, 9, 10, 11, 12} for _, _, _, state in points),
            "Missing bay or player")
    return points


def verify_course_input(path, bench, events, starts, ends):
    controls = [e for e in events if e["kind"] == "course-input"]
    if "keyboard" not in bench:
        require(not controls, "Unexpected keyboard input")
        return
    require(hashlib.sha256((path / "MarathonInput.cs").read_bytes()).hexdigest().upper() == bench["keyboard"],
            "Changed input driver")
    require([e["name"] for e in controls] == list(starts), "Missing course input")
    require(not any(e["kind"] == "command" and
                    ("speedmult" in e["name"].lower() or ".activate " in e["name"].lower()) for e in events),
            "Scripted speed or activation in keyboard run")
    for e in controls:
        name, keys = e["name"], e["data"]
        require(keys["pid"] == bench["session"] and starts[name] <= keys["forward"] < keys["released"] <= ends[name],
                "Missing owned movement or release")
        if name in ("board", "recovery", "ramp"):
            require(keys["forward"] < keys["sprint"] < keys["released"], "Missing sprint input")
        if name == "board":
            require(keys["sprint"] < keys["use"] < keys["released"], "Missing door press")
        else:
            require(not keys["use"], "Unexpected door press")


def boarding_course(bench):
    courses = json.loads(Path(__file__).with_name("BayCourses.json").read_text(encoding="utf-8"))
    ship_list = bench["shipList"].upper()
    course = courses.get(ship_list)
    # The original Marathon captures predate the per-ship course record.
    require(course and bench.get("course", course if ship_list == "00055FBF" else None) == course,
            "Unknown or changed walk-in course")
    require(bench["mode"] in ("Release", "Control") and bench["ship"]["base"] in course["bases"] and
            bench["ship"]["doorBase"] == course["door"], "Wrong ship or bay for course")
    return course


def sprint_speed(points, hz):
    first = next((p for p in points if p[1] <= 12), None)
    last = next((p for p in points if p[1] <= 4), None)
    require(first and last and first[0] < last[0], "Missing approach")
    speed = (first[1]-last[1])*hz/(last[0]-first[0])
    require(speed >= 7, "Approach below 7 m/s")
    return round(speed, 2)


def score_course(path, bench, events):
    course = boarding_course(bench)
    presents = read_presents(path, bench)
    trace = read_trace(path / "ShipObserver.bin", True)["tick"]
    ticks = [stamp for stamp, _ in trace]
    starts = {e["name"]: e["data"]["qpc"] for e in events if e["kind"] == "course-start"}
    ends = {e["name"]: e["data"]["qpc"] for e in events if e["kind"] == "course-end"}
    hz = bench["frequency"]
    if bench["mode"] == "Control":
        require("keyboard" in bench and list(starts) == list(ends) == ["ramp"], "Expected only a ramp sprint")
        verify_course_input(path, bench, events, starts, ends)
        points = course_samples(trace, starts["ramp"], ends["ramp"])
        require(abs(points[0][1]-16) < 1 and abs(points[0][2]) <= 0.1 and
                0 < points[-1][1] <= 2.3 and all(p[3] == 3 for p in points), "Incomplete closed-door control")
        return dict(id=path.name, bench=bench, cleanup="removed", problems=[], review=[],
                    speed=sprint_speed(points, hz), driftMeters=max(abs(p[2]) for p in points),
                    presentMs=intervals(presents, points[0][0], points[-1][0], hz))
    route = ["front", "starboard", "stern", "port", "board"]
    if "recovery" in starts:
        route.append("recovery")
    require(list(starts) == list(ends) == route and
            all(starts[n] < ends[n] for n in route) and
            all(ends[n] < starts[m] for n, m in zip(route, route[1:])), "Incomplete or overlapping course")
    verify_course_input(path, bench, events, starts, ends)
    lap = course_samples(trace, starts["front"], ends["port"])
    board = course_samples(trace, starts["board"], ends["board"])
    recovery = course_samples(trace, starts["recovery"], ends["recovery"]) if "recovery" in starts else []
    require(board[0][3] == 3 and abs(board[0][1]-16) < 1 and abs(board[0][2]) <= 0.10,
            "Missing centered detached start")
    if recovery:
        require(board[-1][3] == recovery[0][3] == 9 and recovery[0][1] > 3, "Missing open-door retry")
    # Coordinates are relative to the outward normal of the door, including side-mounted bays.
    corners = [(10, course["right"]), (-course["back"], course["right"]),
               (-course["back"], -course["left"]), (10, -course["left"])]
    for leg, (x, y) in zip(route[:4], corners):
        _, end_x, end_y, _ = course_samples(trace, starts[leg], ends[leg])[-1]
        require(abs(end_x-x) <= 2 and abs(end_y-y) <= 2, f"Missed {leg} corner")
    require(min(math.hypot(x, y) for _, x, y, _ in lap) < 12, "Lap missed entrance")
    problems, review = [], []
    if any(state != 3 for _, _, _, state in lap):
        problems.append("Door or interior changed during lap")
    if board[-1][3] != 7:
        problems.append("Straight run ended outside the ship")
    # The observer stops reporting world coordinates when the player enters the cabin.
    closest = board[0][1]
    drift = pushback = 0.0
    for _, x, y, state in board:
        if state == 7:
            break
        closest = min(closest, x)
        drift = max(drift, abs(y))
        pushback = max(pushback, x - closest)
    pushback = round(pushback, 2)
    if drift > 0.10:
        problems.append("Straight run strayed over 10 cm from the doorway centerline")
    if pushback > 0.10:
        problems.append("Straight run moved backward over 10 cm")
    log = (path / "logs" / LOG).read_text(encoding="utf-8-sig")
    moves = transitions(log)
    if (recovery or board)[-1][3] == 7:
        require(len(moves) == 1 and not moves[0]["exit"] and "Bay CROSSED dir=BoardDoor atSeam=true" in log,
                "Missing walk-in crossing at seam")
        if moves[0]["loading"]:
            problems.append("Loading screen or fade during transfer")
    else:
        require(not moves, "Unexpected transfer")
    if log.count("Approach PREMOUNT_OK kind=Landed") != 1 or "Bay PROMOTE_PREMOUNT" not in log:
        problems.append("Expected exactly one approach load")
    request = APPROACH.search(log)
    require(request, "Missing walk-in load request timing")
    request_meters, request_ms = map(float, request.groups())
    if request_meters > 12:
        problems.append("Interior load requested outside the 12 m approach radius")
    mounted = next((p for p in board if p[3] & 8), None)
    opening = next((p for p in board if (p[3] & 7) in (1, 2)), None)
    crossed = next((p for p in (recovery or board) if p[3] == 7), None)
    require(mounted and opening and mounted[0] < opening[0], "Missing early mount or door opening")

    # The observer and Present use the same clock. A later stall in the ±250 ms
    # window may be longer than the frame containing the first mounted sample.
    def gap_at_mount(stamps):
        i = bisect.bisect_left(stamps, mounted[0])
        require(0 < i < len(stamps), "Trace did not span the mount")
        return round((stamps[i] - stamps[i-1])*1000/hz, 3)

    door_drift = max(abs(y-opening[2]) for t, _, y, state in board if t >= opening[0] and state != 7)
    if any(not (s & 8) and s != 7 for t, _, _, s in board if t >= mounted[0]):
        problems.append("Interior unloaded while boarding")
    speed = sprint_speed([p for p in board if p[0] < opening[0]], hz)
    windows = {}
    spans = [
            ("Lap", lap[0][0], lap[-1][0]),
            ("Approach", board[0][0], opening[0]),
            ("Mount ±250 ms", mounted[0]-hz//4, mounted[0]+hz//4),
            ("Straight run", board[0][0], board[-1][0])]
    if recovery:
        spans.append(("Open-door retry", recovery[0][0], recovery[-1][0]))
    if crossed:
        spans.append(("Crossing ±250 ms", crossed[0]-hz//4, crossed[0]+hz//4))
    for name, start, end in spans:
        windows[name] = dict(tickMs=intervals(ticks, start, end, hz),
                             presentMs=intervals(presents, start, end, hz))
    for name in ("Lap", "Straight run", "Open-door retry"):
        if name not in windows:
            continue
        row = windows[name]
        if row["presentMs"]["over50"]:
            problems.append(f"{name} had {row['presentMs']['over50']} frame gaps over 50 ms")
        elif row["presentMs"]["over33"]:
            count = row["presentMs"]["over33"]
            review.append(f"{name} had {count} frame gap{'s' if count != 1 else ''} over 33.3 ms")
    distance = sum(math.hypot(a[1]-b[1], a[2]-b[2]) for a, b in zip(lap, lap[1:]))
    return dict(id=path.name, bench=bench, windows=windows, moves=moves, cleanup="removed",
                problems=problems, review=review, lapMeters=round(distance, 1), lapTicks=len(lap),
                lapMounted=sum(bool(p[3] & 8) for p in lap), speed=speed, mountedMeters=mounted[1],
                requestMeters=request_meters, requestMs=request_ms,
                mountTickMs=gap_at_mount(ticks), mountPresentMs=gap_at_mount(presents),
                driftMeters=drift, doorDriftMeters=round(door_drift, 2), pushbackMeters=pushback,
                leadMs=round((opening[0]-mounted[0])*1000/hz), timing={}, allUs={})


def score(path):
    def read_json(file):
        return json.loads((path / file).read_text(encoding="utf-8-sig"))

    result = read_json("result.json")
    require(result["temporaryCleanup"]["status"] == "removed", "Unconfirmed cleanup")
    bench = result["bench"]
    mode, route = bench["mode"], bench["route"]
    missed = route == "Marathon" and result["message"].startswith("Did not enter the cabin.")
    require(result["outcome"] == "passed" or missed, result["message"])
    packaged = packaged_target(bench)
    require(not packaged or route in ("Hatch", "Bay"), "Unsupported route for the packaged target")
    require(bench["schema"] == 2 and bench["runtime"] == "1.16.244.0", "Unsupported schema or runtime")
    verify_workload(path, bench)
    require(bench["session"] == read_json("session.json")["pid"], "Session identity mismatch")
    expected = {"ShipObserver", "AutoStartSFSE", "OSFTestHarness"}
    if route == "Marathon":
        expected.add("OSFRFrameProbe")
    plugin = {"Release": MOD, "Profile": "ShipProfile", "Control": None}[mode]
    if plugin:
        expected.add(plugin)
    require(set(bench["loaded"]) == expected and bench["loaded"] == bench["staged"], "Unexpected module set")
    for key in expected & {"ShipObserver", MOD, "ShipProfile", "OSFRFrameProbe"}:
        require(bench["loaded"][key] == bench["build"]["hashes"][key], "Wrong DLL")
    ini = hashlib.sha256((path / (MOD+".ini")).read_bytes()).hexdigest().upper()
    require(ini == bench.get("effectiveIni", bench["build"]["ini"]), "Wrong INI")
    if plugin and "models" in bench["build"]:
        require(bench["models"] and bench["models"] == bench["build"]["models"], "Wrong ladder models")
    events = [json.loads(line) for line in (path / "events.jsonl").read_text(encoding="utf-8-sig").splitlines()]
    if route == "Marathon":
        require(result["interactive"] == ("keyboard" in bench), "Wrong course control mode")
        verify_input(events, bench)
        bench["fixture"] = [f["sha256"] for f in read_json("fixture.json")["files"]]
        run = score_course(path, bench, events)
        require(not missed or run["problems"], result["message"])
        return run
    windows = capture_windows(events, bench)
    verify_input(events, bench)
    observations = read_trace(path / "ShipObserver.bin", True)["tick"]
    ticks = [start for start, _ in observations]
    if route == "Residency":
        require(mode == "Profile" and "bDynamicResolutionEnabled=0" in bench["display"],
                "Residency requires fixed resolution and the private profile")
        gpu = {(e["name"], e["data"]["round"]): e["data"] for e in events if e["kind"] == "gpu"}
        require(len(gpu) == len(windows) - 1, "Missing GPU windows")
    scopes = read_trace(path / "ShipProfile.bin") if mode == "Profile" else {}
    require(mode != "Profile" or scopes, "Missing internal timings")
    frequency = bench["frequency"]
    rows = {}
    previous = 0
    for w in windows:
        d, name = w["data"], w["name"]
        key = f"{name}.{d['round']}"
        require(d["before"]["qpc"] > previous, "Overlapping captures")
        previous = d["after"]["qpc"]
        m = score_window(w, ticks, scopes, frequency)
        if name in BAY_STATES:
            require(d["before"]["cell"] != bench["ship"]["cell"], "Unexpected boarding")
            m.update(check_bay_window(name, d, observations, gpu[name, d["round"]], frequency))
        if name in STEADY:
            require(m["seconds"] >= bench["seconds"] - .1 and d["before"]["cell"] == d["after"]["cell"],
                    f"Short or unstable {key}")
        elif m["seconds"] < 3.9:
            raise ValueError(f"Short action window {key}")
        if name in ("board", "exit"):
            inside = bench["ship"]["cell"]
            require((d["after"]["cell"] == inside) == (name == "board") and
                    (d["before"]["cell"] == inside) == (name == "exit"), f"Wrong destination {key}")
        if name in ("station", "return"):
            pair = [bench["ship"]["cell"], 0x1285B]
            require([d["before"]["cell"], d["after"]["cell"]] == (pair if name == "station" else pair[::-1]),
                    f"Wrong airlock destination {key}")
        if mode == "Profile":
            us = m["us"]
            require(all(k in us for k in ("frame", "walk", "arrival", "scene", "autosave", "timer")),
                    f"Missing timing scope in {key}")
            # Idle saves leave before querying the UI. Other services may also check menus.
            polls = us.get("menu", {}).get("n", 0) + us.get("save_idle", {}).get("n", 0)
            require(polls >= us["autosave"]["n"] - 1, f"Incomplete autosave coverage in {key}")
            require(abs(us["frame"]["n"] - m["tickMs"]["n"]) <= max(4, .05*m["tickMs"]["n"]),
                    f"Poor OnFrame coverage in {key}")
        rows[key] = m

    log = (path / "logs" / (LOG if plugin == MOD else plugin+".log")).read_text(encoding="utf-8-sig") if plugin else ""
    if plugin:
        require("[Hook] Installed" in log and "[Config] Loaded" in log, "Missing hook or configuration evidence")
        if packaged:
            require("Registered BSService" not in log, "Unexpected debug log for the shipping target")
        else:
            require("Registered BSService" in log, "Missing frame-pump evidence")
        if route == "Residency":
            require(("Bay OPEN_HOLD dir=BoardDoor" in log) != bool(bench.get("closedOnly")) and "Bay CROSSED" not in log and
                    re.search(r"DETACH_MANAGED .*ok=true", log), "Missing door or detach evidence")
        elif not packaged and route != "Dock":
            require(log.count("Approach PREMOUNT_OK kind=Landed") >= 2 and
                    re.search(r"DETACH_MANAGED .*ok=true .*reason='approach walk-away'", log),
                    "Unconfirmed approach cycle")
        if route == "Bay":
            verify_bay_crossings(windows, bench["ship"])
            if packaged:
                require("walkThrough=true" in log and bench["shipList"] == "00055FBF" and
                        bench["ship"]["base"] == "000F2C63" and
                        bench["ship"]["doorBase"] == "001721E1", "Unexpected packaged bay fixture")
            else:
                count = bench["rounds"]
                require(log.count("Bay OPEN_HOLD dir=BoardDoor") == count and
                        log.count("reason='return bay Door B auto-close'") == count and
                        re.findall(r"Bay CROSSED dir=(\w+)", log) == ["BoardDoor", "ExitDoor"]*count,
                        "Missing bay hold, crossing or close")
        if route == "Dock":
            # Builds up to 0.2.0 loaded the Eye ahead. Later ones wait until the player goes in.
            require(re.search(r"PREMOUNT_(SKIP reason=SceneWaitsInside|OK) kind=DockedBoardPartner", log),
                    "Missing station door")
        if route == "Ladder":
            count = bench["rounds"]
            require(result["interactive"] and "ladderClimb=true" in log and
                    re.findall(r"Hatch CROSSED to=(inside|outside)", log) == ["inside", "outside"]*count and
                    re.findall(r"Climbing (up|down) at hatch", log) == ["up", "down"]*count and
                    log.count("[Ladder] Climb ended") == 2*count and "Hatch SHUT" in log,
                    "Incomplete ladder evidence")
        if route == "Hatch" and (packaged or "models" in bench["build"]):
            require("ladderClimb=false" in log, "Direct hatch route attempted a climb")
    moves = transitions(log, packaged=packaged)
    if plugin:
        rounds = 0 if route == "Residency" else bench["rounds"]
        require(len(moves) == 2 * rounds, "Unexpected transition count")
        for i, move in enumerate(moves):
            if route == "Dock":
                # Both ends of a docked trip are interiors. landedExit stays false.
                move["direction"] = "return" if i % 2 else "station"
            else:
                require(move["exit"] == bool(i % 2), "Wrong move direction")
                move["direction"] = "exit" if move["exit"] else "board"
    problems = []
    review = []
    for move in moves:
        if move["loading"]:
            problems.append(f"Load/fader on #{move['id']}")
        worst = move["totalMs"] if packaged else max(move["totalMs"], move["settleMs"])
        if worst > 100:
            problems.append(f"Over 100 ms on #{move['id']}")
        elif worst > 50:
            review.append(f"Over 50 ms on #{move['id']}")
    for key, m in rows.items():
        if m["over50"]:
            review.append(f"{key} had {m['over50']} tick gap{'s' if m['over50'] != 1 else ''} over 50 ms")
    timed = bay_switch_gaps(observations, frequency) if route == "Residency" else {}
    for action in ("board", "exit", "station", "return"):
        peaks = [m["tickMs"]["max"] for key, m in rows.items() if key.startswith(action + ".")]
        if peaks:
            timed[action + ".peakGapMs"] = summary(peaks)
    for direction in ("board", "exit", "station", "return"):
        group = [m for m in moves if m["direction"] == direction]
        if group:
            for metric in ("totalMs", "settleMs", "outsideMs" if direction == "exit" else "insideMs"):
                if packaged and metric == "settleMs":
                    continue
                timed[f"{direction}.{metric}"] = summary([m[metric] for m in group])
    for label, pattern in [("mountMs", r"PREMOUNT_OK .*?attachMs=([\d.]+)"),
                           ("detachMs", r"DETACH_MANAGED .*?ok=true ms=([\d.]+)"),
                           ("arrivalWaitMs", r"waited ([\d.]+) ms for it")]:
        values = list(map(float, re.findall(pattern, log)))
        if values:
            timed[label] = summary(values)
    # Catch expensive one-off operations during setup and between windows too.
    first, last = windows[0]["data"]["before"]["qpc"], windows[-1]["data"]["after"]["qpc"]
    all_us = {}
    for kind, samples in scopes.items():
        durations = [d * 1e6 / frequency for t, d in samples if first <= t < last]
        if durations:
            all_us[kind] = summary(durations)
    bench["fixture"] = [f["sha256"] for f in read_json("fixture.json")["files"]]
    return dict(id=path.name, bench=bench, windows=rows, moves=moves, timing=timed, allUs=all_us,
                review=review, problems=problems, cleanup="removed")


def comparison(run, baseline):
    """Reject different environments. Allow code changes in the measured DLL."""
    old, new = baseline["bench"], run["bench"]
    require(new["route"] != "Marathon", "Compare the individual Marathon course reports")
    keys = ("schema", "mode", "route", "rounds", "seconds", "cpu", "ram", "gpu", "prefs", "clientPx",
            "address", "fixture", "runtime", "scenario")
    differences = [key for key in keys if old[key] != new[key]]
    if bool(old.get("closedOnly")) != bool(new.get("closedOnly")):
        differences.append("closedOnly")
    if packaged_target(old) != packaged_target(new):
        differences.append("release target")
    for key in ("doorBase", "base"):
        if old["ship"][key] != new["ship"][key]:
            differences.append("ship." + key)
    for key in ("OSFTestHarness", "AutoStartSFSE", "ShipObserver"):
        if old["loaded"][key] != new["loaded"][key]:
            differences.append(key)
    if old["build"]["ini"] != new["build"]["ini"]:
        differences.append("ini")
    for key in ("models", "effectiveIni"):
        if old.get(key) != new.get(key):
            differences.append(key)
    require(not differences, "Incomparable baseline: " + ", ".join(differences))
    deltas = {}

    def compare(label, prev, now, relative, floor):
        change = now - prev
        deltas[label] = dict(previous=prev, current=now, delta=round(change, 4),
                             percent=round(100*change/prev, 2) if prev else None,
                             review=change > max(floor, prev * relative))

    for key, metrics in baseline["windows"].items():
        if key.split(".")[0] not in STEADY:
            continue
        now = run["windows"][key]
        compare(key + ".tickP95Ms", metrics["tickMs"]["p95"], now["tickMs"]["p95"], .1, .5)
        compare(key + ".privateMiB", metrics["privateMiB"], now["privateMiB"], .05, 128)
        if "us" in metrics:
            compare(key + ".frameMeanUs", metrics["us"]["frame"]["mean"], now["us"]["frame"]["mean"], .2, 1)
    for key, metrics in baseline["timing"].items():
        if key.endswith((".totalMs", ".settleMs", ".peakGapMs")):
            compare(key, metrics["p50"], run["timing"][key]["p50"], .2, 2)
    return deltas


def save_baseline(directory, run):
    """Keep each distribution on one line for small, reviewable snapshots."""
    directory.mkdir(parents=True, exist_ok=True)
    destination = directory / (run["id"] + ".json")
    record = {key: value for key, value in run.items() if key not in ("comparison", "baseline")}

    def encode(value, indent=""):
        if not isinstance(value, dict) or not value or "p95" in value:
            return json.dumps(value, ensure_ascii=False)
        pad = indent + "  "
        items = [pad + json.dumps(k) + ": " + encode(v, pad) for k, v in value.items()]
        return "{\n" + ",\n".join(items) + "\n" + indent + "}"

    with destination.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(encode(record) + "\n")
    return destination


def bay_report(run):
    b = run["bench"]
    windows = run["windows"]
    lines = ["", "## Stationary bay", "",
             f"Ship list {b['shipList']}, template {b['ship']['base']}, "
             f"{b['clientPx'][0]} × {b['clientPx'][1]}. "
             f"Each row averages {b['rounds']} windows of {b['seconds']} seconds. "
             "The observer checks the door, interior scene and first-person pose on each update.", "",
             "State | Mean ms | Mean p95 ms | CPU cores | 3D busy % | Dedicated MiB | Private MiB",
             "---|---:|---:|---:|---:|---:|---:"]
    labels = {"openBay": "Open, loaded", "closed": "Closed, loaded", "detached": "Closed, detached"}
    means = {}
    for state, label in labels.items():
        if state == "openBay" and b.get("closedOnly"):
            continue
        rows = [windows[f"{state}.{i+1}"] for i in range(b["rounds"])]
        means[state] = [m["tickMs"]["mean"] for m in rows]
        metrics = [statistics.fmean(means[state]), statistics.fmean(m["tickMs"]["p95"] for m in rows)]
        metrics.extend(statistics.fmean(m[k] for m in rows)
                       for k in ("cores", "gpu3dPct", "dedicatedMiB", "privateMiB"))
        lines.append(label + " | " + " | ".join(f"{value:.2f}" for value in metrics))
    lines.extend(["", "Paired reductions in mean update interval. Positive means faster.", ""])
    for label, left, right in (("Close", "openBay", "closed"), ("Detach", "closed", "detached")):
        if left not in means:
            continue
        values = [a - b for a, b in zip(means[left], means[right])]
        change = statistics.fmean(values)
        percent = 100 * change / statistics.fmean(means[left])
        lines.append(f"- {label} {change:+.3f} ms ({percent:+.2f}%). "
                     "By round " + ", ".join(f"{v:+.3f}" for v in values) + " ms.")
    lines.extend(["", "3D busy is the busiest Windows 3D engine for this process. Memory is sampled at window end. "
                  "Detachment removes the interior scene. Assets may stay cached. "
                  "Peak gaps cover a quarter second either side of the observed switch. "
                  "Mount and detach timings cover only the engine call."])
    return lines


def course_report(run):
    course = boarding_course(run["bench"])
    if run["bench"]["mode"] == "Control":
        return (f"# {course['name']} ramp control · {course['bay']}\n\n{run['id']}\n\n"
                f"With {MOD} absent, the player sprinted at {run['speed']} m/s from 12 m to 4 m. "
                f"Peak lateral offset was {run['driftMeters']} m. Worst frame gap was {run['presentMs']['max']:.2f} ms. "
                "The run stopped before activation. It measures only the approach.\n")
    lines = [f"# {course['name']} boarding · {course['bay']}", "", f"{run['id']} · {run['bench']['build']['revision']}", "",
             f"The interior was mounted on {run['lapMounted']} of {run['lapTicks']} updates over a {run['lapMeters']} m lap.",
             f"The player covered the approach from 12 m to 4 m at {run['speed']} m/s. "
             f"The load request took {run['requestMs']:.2f} ms at {run['requestMeters']} m. "
             f"The interior mounted at {run['mountedMeters']} m, {run['leadMs']} ms before the door began opening. "
             f"The first mounted sample followed a {run['mountTickMs']:.2f} ms game update gap "
             f"and fell in a {run['mountPresentMs']:.2f} ms frame.", "",
             f"The largest sideways offset was {run['driftMeters']} m. "
             f"From the start of door movement, lateral position changed by up to {run['doorDriftMeters']} m. "
             f"The largest backward movement was {run['pushbackMeters']} m.", "",
             "Window | Frames | Median ms | p99 ms | Worst ms | Over 33 ms | Over 50 ms | Worst game update ms",
             "---|---:|---:|---:|---:|---:|---:|---:"]
    for name, row in run["windows"].items():
        f = row["presentMs"]
        lines.append(f"{name} | {f['n']} | {f['p50']:.2f} | {f['p99']:.2f} | {f['max']:.2f} | "
                     f"{f['over33']} | {f['over50']} | {row['tickMs']['max']:.2f}")
    controls = ("The keyboard run uses W for the lap, Shift for the sprint and E on the bay door."
                if "keyboard" in run["bench"] else
                "The background course uses auto-move with a speed multiplier and scripted door activation.")
    lines.extend(["", "Frame times are gaps between engine Present calls. Windows overlap. " + controls, ""])
    lines.extend("- " + item for item in run["problems"] + run["review"])
    return "\n".join(lines) + "\n"


def report(run):
    b = run["bench"]
    if b["route"] == "Marathon":
        return course_report(run)
    lines = [f"# {run['id']}", "", f"{b['route']} / {b['mode']} · {b['cpu'].strip()} · Starfield {b['runtime']}",
             "", f"Build {b['build']['revision']} · temporary profile removed", "",
             "## Game-thread update intervals in ms", "",
             "Window | N | Mean | p50 | p95 | p99 | Max | >50 | >100 | CPU cores | Private MiB",
             "---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:"]
    for key, m in run["windows"].items():
        t = m["tickMs"]
        lines.append(f"{key} | {t['n']} | {t['mean']:.2f} | {t['p50']:.2f} | {t['p95']:.2f} | "
                     f"{t['p99']:.2f} | {t['max']:.2f} | {m['over50']} | {m['over100']} | "
                     f"{m['cores']:.2f} | {m['privateMiB']}")
    if b["route"] == "Residency":
        lines.extend(bay_report(run))
    for title, data in [("Transition times in ms", run["timing"]), ("Inclusive scopes in µs", run["allUs"])]:
        if data:
            lines.extend(["", "## " + title, "", "Metric | N | Mean | p50 | p95 | p99 | Max",
                          "---|---:|---:|---:|---:|---:|---:"])
            for key, s in data.items():
                lines.append(f"{key} | {s['n']} | {s['mean']} | {s['p50']} | {s['p95']} | {s['p99']} | {s['max']}")
    if "comparison" in run:
        lines.extend(["", f"## Changes from {run['baseline']}", "", "Metric | Before | Now | Change | Review",
                      "---|---:|---:|---:|---"])
        for key, d in run["comparison"].items():
            lines.append(f"{key} | {d['previous']} | {d['current']} | {d['delta']:+} | {'Review' if d['review'] else ''}")
    lines.extend(["", "## Findings", ""])
    changes = [f"Review {key} against the baseline" for key, d in run.get("comparison", {}).items() if d["review"]]
    lines.extend("- " + item for item in run["problems"] + run["review"] + changes or ["No threshold exceeded."])
    if packaged_target(b):
        lines.append("\nThe shipping DLL omits approach and settling diagnostics. "
                     "Recovery is covered by the observer's tick gaps only.")
    lines.extend(["", "Tick gaps measure game-thread queue cadence and can include missed callbacks. "
                  "CPU and memory are for the entire game. "
                  "Scopes overlap and include engine calls. Short series have p95 and p99 equal to the maximum."])
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--save-baseline", type=Path, help="Archive a complete capture without replacing earlier snapshots")
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=False, parents=True)
    try:
        run = score(args.capture)
        if args.baseline:
            old = json.loads(args.baseline.read_text(encoding="utf-8"))
            run["comparison"] = comparison(run, old)
            run["baseline"] = old["id"]
        run["outcome"] = "failed" if run["problems"] else "passed"
        (args.out / "report.md").write_text(report(run), encoding="utf-8")
        code = int(bool(run["problems"]))
    except (OSError, ValueError, KeyError, IndexError, TypeError, struct.error, ZeroDivisionError) as exc:
        run = dict(id=args.capture.name, outcome="blocked", error=str(exc))
        code = 2
    run["scorer"] = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
    (args.out / "metrics.json").write_text(json.dumps(run, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    if args.save_baseline and code != 2:
        try:
            print("Saved", save_baseline(args.save_baseline, run))
        except OSError as exc:
            print("Baseline not saved", exc, file=sys.stderr)
            return 2
    print(run["id"], run["outcome"], run.get("error", ""), *run.get("problems", []))
    for key, d in run.get("comparison", {}).items():
        if d["review"]:
            print("Review", key, d["previous"], "->", d["current"])
    return code


if __name__ == "__main__":
    sys.exit(main())
