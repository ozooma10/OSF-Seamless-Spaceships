"""Score the private docked walk in millimetres. Also used by the live PowerShell fixture."""

import json
import math
import re
import sys
from pathlib import Path

LIMIT = 10  # Strict, including at the native transfer itself.

# First-person stock passes only. In the mounted passage frame, X = 0
# and local Y increases into the station.
# Only permanent station records identify a survey. Never reuse generated ship IDs.
STOCK = {
    ("002AB8F0", "0021400B"): dict(
        source="20261230-223950-370-DenDeckProfile",
        extension="20261231-035614-130-DenDeckProfile",
        crest_extension="20261231-144510-001-DenDeckProfile",
        runtime="1.16.244.0",
        # The station kit is identical. The second ESM shares a private floor
        # between ship and chamber, so its exact loose mesh is required too.
        payloads=(
            ("430B452A49D7A30850DE3E7E1E926A67979531A00003B6DFE656440C1777142A", None),
            ("397761C3BE427357B4B0A12BA45199EDF584E37C36E104DE4514FB33AA01C746",
             "CA04D81C773912CF4CB723308F802CEC95C026F2F0CB4E2C5432CA11679631F7"),
        ),
        vessel="002AB7CF", base="00169FAB", port=(46, 43.9, 2, 4.712389), kit=(46, 39.3, 2, 3.141593),
        control=(46, 42.75, 2.01), flat=10,
        crest_end=-2413.5,  # Last stock plateau before the descent. Coverage only.
        # Actual settled starts (local Y, height), rounded to the observer's
        # coordinate precision. Average repeats at the same coordinate.
        starts=[(-2941.9, 22.387), (-2941.5, 22.572), (-2929.7, 29.104),
                (-2924.8, 32.070), (-2924.3, 32.288), (-2918.1, 34.580),
                (-2917.5, 34.797), (-2903.6, 38.761), (-2902.7, 38.684),
                (-2887.1, 44.308), (-2886.2, 44.566), (-2859.5, 51.110),
                (-2833.6, 55.553), (-2763.0, 58.335), (-2747.0, 58.942),
                # Settled crest starts only. Retain the original walking ranges.
                (-2742.0, 58.942), (-2740.0, 58.942), (-2738.0, 58.942),
                (-2737.0, 58.942), (-2735.0, 58.942), (-2732.0, 58.942)],
        # Extended stock walks through the first sample inside the original
        # survey. Use that sample only to bracket positions before the join.
        approach=[
            [(-2941.9, 22.387), (-2926.2, 30.009), (-2900.8, 40.890), (-2864.8, 52.556)],
            [(-2929.7, 29.101), (-2909.7, 36.832), (-2880.5, 48.054)],
            [(-2924.8, 32.070), (-2920.2, 32.070), (-2885.9, 46.601)],
            [(-2918.1, 34.580), (-2902.2, 39.293), (-2878.7, 47.444)],
            [(-2903.6, 38.761), (-2889.3, 43.427), (-2867.4, 50.040)],
            [(-2941.5, 22.572), (-2924.5, 30.791), (-2899.4, 41.574), (-2865.3, 52.647)],
            [(-2929.7, 29.106), (-2927.2, 29.106), (-2892.6, 44.397), (-2855.1, 56.197)],
            [(-2924.3, 32.288), (-2909.2, 36.714), (-2886.8, 44.982)],
            [(-2917.5, 34.797), (-2903.9, 38.551), (-2883.0, 45.844)],
            [(-2902.8, 38.684), (-2891.1, 42.772), (-2871.2, 49.710)],
        ],
        # Local (Y, Z) for each stock walk starting on the cover, stopping
        # at its first settled flat point. The two starts at -3200 were on
        # the approach, outside the native arrival strip.
        walks=[
            [(-2887.1, 44.308), (-2849, 55.154), (-2756.1, 74.718), (-2623.8, 70.858),
             (-2474.6, 70.858), (-2336.8, 15.146), (-2204.1, 10)],
            [(-2859.5, 51.108), (-2817.2, 59.956), (-2722.3, 72.161), (-2595.9, 68.58),
             (-2455.9, 68.58), (-2327, 15.266), (-2206.9, 10)],
            [(-2833.6, 55.553), (-2783.8, 62.423), (-2698.7, 61.89), (-2564.8, 61.89),
             (-2421.1, 61.89), (-2284.2, 41.555), (-2142.5, 10)],
            [(-2763, 58.433), (-2720, 58.448), (-2622.8, 58.461), (-2491.6, 49.547),
             (-2347.7, 38.405), (-2208.3, 10)],
            [(-2747, 58.942), (-2688, 58.942), (-2594.5, 58.942), (-2470.2, 58.942),
             (-2326.8, 4.323), (-2199.9, 10)],
            [(-2886.2, 44.566), (-2831.1, 60.354), (-2741.4, 70.124), (-2620.4, 69.586),
             (-2467, 69.586), (-2327.5, 56.323), (-2205.6, 26.113), (-2055.2, 10)],
            [(-2859.5, 51.111), (-2813.2, 60.817), (-2706.9, 73.702), (-2564.4, 69.33),
             (-2413.5, 69.33), (-2273.4, 48.824), (-2126.1, 10)],
            [(-2747, 58.942), (-2696.4, 58.942), (-2607.9, 58.942), (-2464.5, 57.525),
             (-2319.6, 31.351), (-2171.9, 10)],
        ],
    )
}


def number(value):
    if isinstance(value, bool):
        raise ValueError("invalid coordinate")
    n = float(value)
    if not math.isfinite(n):
        raise ValueError("non-finite coordinate")
    return n


def mm(row, key):
    return round(number(row[key]) * 1000, 6)


def stock_profile(result):
    berth = result["berth"]
    station = berth["station"]
    profile = STOCK.get((station["port"], station["ref"]))
    if not profile:
        return None
    kit = result["kits"]["B"]
    direct = result["control"]["B"]
    control = result["stages"]["control-B"]["game"]
    vessel = profile["vessel"]

    def pose(row):
        return tuple(number(row[k]) for k in ("x", "y", "z", "yaw"))

    hashes = result["hashes"]
    payload = hashes["OSFDockedRoom.esm"], hashes.get("Floor.nif")
    if not (result["runtime"] == profile["runtime"] and payload in profile["payloads"]
            and station["vessel"] == kit["vessel"] == berth["partner"] == direct["owner"] == vessel
            and station["port"] == kit["mounted"] == direct["cell"] == f"{control['cellFormId']:08X}"
            and station["base"] == profile["base"] and pose(station) == profile["port"] and pose(kit) == profile["kit"]
            and control["loaded"] is True and control["snapshotStale"] is False
            and math.dist([number(control["position"][k]) for k in "xyz"], profile["control"]) <= .002):
        raise ValueError("survey identity, placement or direct boarding control changed")
    return profile


def interpolate(points, y):
    for (a, low), (b, high) in zip(points, points[1:]):
        if a <= y <= b:
            return round(low + (high - low) * (y - a) / (b - a), 3)
    raise ValueError(f"outside the surveyed positions at Y={y} mm")


def on_extension(profile, y):
    return y < min(path[0][0] for path in profile["walks"])


def moving_range(profile, y):
    """Allow the observed variation at this position, never a global peak."""
    if on_extension(profile, y):
        heights = [interpolate(path, y) for path in profile["approach"] if path[0][0] <= y <= path[-1][0]]
        if not heights:
            raise ValueError(f"outside the surveyed walks at Y={y} mm")
    else:
        heights = [interpolate(path, y) if y < path[-1][0] else profile["flat"]
                   for path in profile["walks"] if path[0][0] <= y]
    return min(heights), max(heights)


def room_events(result, log):
    """Only score the mounted walk, ending at the pre-undock snapshot."""
    lines = log.splitlines()
    end = result.get("floorLogLines", len(lines))
    if type(end) is not int or not 0 < end <= len(lines):
        raise ValueError("missing pre-undock window")
    start = next((i for i in reversed(range(end)) if "[Dock] mounted=" in lines[i]), None)
    if start is None:
        raise ValueError("missing passage mount")
    for i in range(start + 1, end):
        _, tag, event = lines[i].partition("[Room] ")
        if tag and event.startswith(("Walk ", "PositionPlayer ", "cell=")):
            yield i + 1, event, dict(re.findall(r"\b(\w+)=(\S+)", event))


def check_deck(result, log):
    """Keep raw excursions, coverage and the error against stock separate."""
    report = dict(passed=False, status="unverified", limitMm=LIMIT, transfers=[], missing=[])
    try:
        _measure(result, log, report)
    except (KeyError, TypeError, ValueError, OverflowError) as exc:
        report["missing"].append(str(exc))
    if "violation" in report:
        report["status"] = "height-error"
    elif not report["missing"]:
        report.update(passed=True, status="stock-relief" if report.get("profile") else "level")
    return report


def _measure(result, log, report):
    berth = result["berth"]
    ship, station = (berth[side]["port"] for side in ("ship", "station"))
    room = result["stages"]["walk-A-start"]["observer"]["A"]["transition"]
    path = [ship, room, station, room, ship]
    if len(set(path)) != 3 or not all(re.fullmatch("[0-9A-F]{8}", v) and int(v, 16) for v in path):
        raise ValueError("invalid cell path")
    profile = stock_profile(result)
    if profile:
        report["profile"] = profile["source"]

    raw = []
    visit = count = 0
    station_phase = "arrival"
    walk_start = 0
    min_seen, max_seen = math.inf, -math.inf
    crest_samples = descent_samples = 0
    cleared = False
    last_y = None
    worst = 0

    def compare(reading, z, low=0, high=0):
        nonlocal worst
        error = round(z - min(max(z, low), high), 6)
        worst = max(worst, abs(error))
        if abs(error) >= LIMIT:
            report.setdefault("violation", dict(**reading, heightMm=z, errorMm=error, expectedMm=[low, high]))

    def missing(reason):
        if reason not in report["missing"]:
            report["missing"].append(reason)

    for line, event, row in room_events(result, log):
        if event.startswith("Walk "):
            if not profile or visit != 2:
                continue
            if event.startswith("Walk begin "):
                walk_start = count
                target = number(row["target"])
                if station_phase == "arrival" and target > 0:
                    if not count:
                        missing("no station observation between transfer and walking")
                    station_phase = "outbound"
                elif station_phase == "flat" and target < 0:
                    station_phase = "return"
                else:
                    raise ValueError(f"unexpected station walk at line {line}")
            elif event.startswith("Walk end ") and station_phase in ("outbound", "return"):
                if row["timeout"] != "false":
                    missing(f"{station_phase} walk timed out")
                if count == walk_start:
                    missing(f"no observations during {station_phase} walk")
                station_phase = "flat" if station_phase == "outbound" else "returned"
            else:
                raise ValueError(f"unexpected walk event at line {line}")
            # No second allowance on the walk back towards the chamber.
            continue

        transfer = event.startswith("PositionPlayer ")
        if transfer:
            if (not count or visit >= 4 or row["from"] != path[visit] or row["to"] != path[visit + 1]
                    or row["returned"] != "true"):
                raise ValueError(f"unexpected transfer at line {line}")
            if visit == 2 and profile:
                if not (crest_samples and descent_samples and cleared):
                    missing("incomplete walk across the surveyed strip and onto the flat deck")
                if station_phase != "returned":
                    missing("incomplete station return walk")
            visit += 1
            count = 0
        else:
            if row["cell"] != path[visit]:
                raise ValueError(f"unexpected cell at line {line}")
            count += 1

        z = mm(row, "z")
        raw.append(z)
        reading = dict(line=line, cell=path[visit], phase="transfer" if transfer else "deck")
        if transfer:
            report["transfers"].append(dict(destination=path[visit], heightMm=z))
        else:
            low, high = mm(row, "zMin"), mm(row, "zMax")
            if not low <= z <= high:
                raise ValueError(f"invalid height range at line {line}")
            raw.extend((low, high))

        # Transfer Z is in the destination frame. Ship, chamber and unsurveyed
        # stations retain the original absolute limit, including hidden extrema.
        if visit != 2 or not profile:
            compare(reading, z)
            if not transfer:
                compare(reading, low)
                compare(reading, high)
            continue

        if transfer:
            if "x" not in row or "y" not in row:
                missing("station transfer has no recorded XY")
                continue
        else:
            # Extrema persist for an entire visit. Never assign a previous
            # peak to the position at which it happens to be reported again.
            min_seen, max_seen = min(min_seen, z), max(max_seen, z)
            if row.get("row") != str(count):
                missing("station position sequence missing or interrupted")
            if (min_seen, max_seen) != (low, high):
                missing("station extrema include unlocated samples")

        x, y = mm(row, "x"), mm(row, "y")
        if abs(x) > 2:
            raise ValueError(f"outside surveyed centerline at line {line}")
        reading.update(xMm=x, yMm=y)
        flat = profile["flat"]
        if station_phase == "arrival":
            expected = interpolate(profile["starts"], y)
            if on_extension(profile, y):
                report["profileExtension"] = profile["extension"]
            elif y > max(path[0][0] for path in profile["walks"]):
                report["profileExtension"] = profile["crest_extension"]
            sample = dict(xMm=x, yMm=y, heightMm=z, stockMm=expected, errorMm=round(z - expected, 3))
            if transfer:
                report["transfers"][-1].update(sample)
            else:
                report.setdefault("stationStart", sample)
            compare(reading, z, expected, expected)
            last_y = y
        elif station_phase == "outbound" and not cleared:
            if last_y is None or y < last_y - 2:
                raise ValueError("missing arrival or reversed station walk")
            last_y = y
            if y >= max(walk[-1][0] for walk in profile["walks"]):
                cleared = True
                compare(reading, z, flat, flat)
            else:
                if y <= profile["crest_end"]:
                    crest_samples += 1
                else:
                    descent_samples += 1
                reading["phase"] = "stock-motion"
                compare(reading, z, *moving_range(profile, y))
        else:
            compare(reading, z, flat, flat)

    if visit != 4 or not count:
        raise ValueError("incomplete round trip")
    report.update(rawMm=[min(raw), max(raw)], maxObservedErrorMm=worst)
    if profile:
        report["motionSamples"] = dict(crest=crest_samples, descent=descent_samples)
    recorded = result.get("floorRange")
    if recorded and report["rawMm"] != [mm(recorded, k) for k in ("min", "max")]:
        missing("raw height range disagrees with live measurement")


if __name__ == "__main__":
    if len(sys.argv) == 2:
        folder = Path(sys.argv[1])
        result = json.loads((folder / "result.json").read_text("utf-8-sig"))
        log = (folder / "logs/RoomObserver.log").read_text("utf-8-sig")
    else:
        payload = json.load(sys.stdin)
        result, log = payload["result"], payload["log"]
    verdict = check_deck(result, log)
    print(json.dumps(verdict, indent=2, allow_nan=False))
    # The live fixture consumes the verdict after the release check.
    if len(sys.argv) == 2:
        sys.exit(0 if verdict["passed"] else 1 if verdict["status"] == "height-error" else 2)
