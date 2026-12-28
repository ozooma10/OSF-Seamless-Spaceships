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
STEADY = {"idle", "near", "far", "interior", "hold", "arrival", "docked"}
MOD = "OSF Seamless Spaceships"
EVENT = struct.Struct("<qII")
COMPLETE = re.compile(
    r"Transition #(\d+) COMPLETE landedExit=(\w+) totalMs=([\d.]+) moveIntMs=([\d.]+) "
    r"moveExtMs=([\d.]+) loadMenu=(\w+) fader=(\w+)")
SETTLED = re.compile(r"Transition #(\d+) SETTLED longestFrameMs=([\d.]+)")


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


def score(path):
    def read_json(file):
        return json.loads((path / file).read_text(encoding="utf-8-sig"))

    result = read_json("result.json")
    require(result["outcome"] == "passed", result["message"])
    require(result["temporaryCleanup"]["status"] == "removed", "Unconfirmed cleanup")
    bench = result["bench"]
    mode, route = bench["mode"], bench["route"]
    packaged = packaged_target(bench)
    require(not packaged or route in ("Hatch", "Bay"), "Unsupported route for the packaged target")
    require(bench["schema"] == 2 and bench["runtime"] == "1.16.244.0", "Unsupported schema or runtime")
    verify_workload(path, bench)
    require(bench["session"] == read_json("session.json")["pid"], "Session identity mismatch")
    expected = {"ShipObserver", "AutoStartSFSE", "OSFTestHarness"}
    plugin = {"Release": MOD, "Profile": "ShipProfile", "Control": None}[mode]
    if plugin:
        expected.add(plugin)
    require(set(bench["loaded"]) == expected and bench["loaded"] == bench["staged"], "Unexpected module set")
    for key in expected & {"ShipObserver", MOD, "ShipProfile"}:
        require(bench["loaded"][key] == bench["build"]["hashes"][key], "Wrong DLL")
    ini = hashlib.sha256((path / (MOD+".ini")).read_bytes()).hexdigest().upper()
    require(ini == bench.get("effectiveIni", bench["build"]["ini"]), "Wrong INI")
    if plugin and "models" in bench["build"]:
        require(bench["models"] and bench["models"] == bench["build"]["models"], "Wrong ladder models")
    events = [json.loads(line) for line in (path / "events.jsonl").read_text(encoding="utf-8-sig").splitlines()]
    windows = capture_windows(events, bench)
    verify_input(events, bench)
    ticks = [start for start, _ in read_trace(path / "ShipObserver.bin", True)["tick"]]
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

    log = (path / "logs" / (plugin+".log")).read_text(encoding="utf-8-sig") if plugin else ""
    if plugin:
        require("[Hook] Installed" in log and "[Config] Loaded" in log, "Missing hook or configuration evidence")
        if packaged:
            require("Registered BSService" not in log, "Unexpected debug log for the shipping target")
        else:
            require("Registered BSService" in log, "Missing frame-pump evidence")
        if not packaged and route != "Dock":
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
            require("PREMOUNT_OK kind=DockedBoardPartner" in log, "Missing station mount")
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
        require(len(moves) == 2 * bench["rounds"], "Unexpected transition count")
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
    timed = {}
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
    keys = ("schema", "mode", "route", "rounds", "seconds", "cpu", "ram", "gpu", "prefs", "clientPx",
            "address", "fixture", "runtime", "scenario")
    differences = [key for key in keys if old[key] != new[key]]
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


def report(run):
    b = run["bench"]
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
