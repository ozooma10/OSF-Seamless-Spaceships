"""Compares runs of Test-PerformanceMode.ps1: how long frames take in each still view, and what each step along the way costs.

Give all runs of the same ship. Every number is the median over all rounds, with the lowest and highest round behind it.
"""

import argparse
import collections
import json
import statistics
from pathlib import Path

from score import intervals, read_presents, read_trace, require

OPEN_OR_OPENING, MOUNTED, INSIDE = {1, 2}, 8, 7


def read_run(path: Path) -> tuple[dict, list[dict]]:
    run = json.loads((path / "result.json").read_text("utf-8-sig"))
    require(run["outcome"] == "passed", f"{path.name} did not pass")
    bench = run["bench"]
    hz = bench["frequency"]
    events = [json.loads(line) for line in (path / "events.jsonl").read_text("utf-8-sig").splitlines()]
    presents = read_presents(path, bench)
    ticks = read_trace(path / "ShipObserver.bin", True)["tick"]
    # The held views have their graphics memory in an event of its own.
    held_vram = {(event["name"], event["data"]["round"]): event["data"]["before"]["dedicatedBytes"]
                 for event in events if event["kind"] == "gpu"}
    rows = []
    for event in events:
        if event["kind"] not in {"window", "step"}:
            continue
        data = event["data"]
        still = event["kind"] == "window"
        start, end = (data[side]["qpc"] if still else data[side] for side in ("before", "after"))
        frames = intervals(presents, start, end, hz)
        states = [bits for stamp, bits in ticks if start <= stamp <= end]
        row = {"mode": bench["mode"], "name": event["name"], "round": data["round"], "still": still,
               "ms": frames["mean"], "p99": frames["p99"], "worst": frames["max"], "over33": frames["over33"]}
        if still:
            row["ram"] = data["after"]["privateBytes"] / 2**30
            row["vram"] = (data.get("dedicatedBytes") or held_vram[event["name"], data["round"]]) / 2**30
            outside = [bits for bits in states if bits not in (0, INSIDE)]
            if bench["mode"] == "Held":
                row["state"] = str(statistics.mode(states))
            elif outside:
                loaded = sum(bool(bits & MOUNTED) for bits in outside) / len(outside)
                row["state"] = f"loaded {loaded:.0%}, door open {sum(bits & 7 in OPEN_OR_OPENING for bits in outside) / len(outside):.0%}"
            else:
                row["state"] = "inside"
        elif event["name"] == "open":
            opened = next((stamp for stamp, bits in ticks if stamp >= start and bits != INSIDE and bits & 7 in OPEN_OR_OPENING), None)
            require(opened, "The door never opened")
            row["wait"] = (opened - start) * 1000 / hz
        rows.append(row)
    require(rows, f"{path.name} has no measurements")
    return bench, rows


def show(values: list[float], digits: int = 2) -> str:
    return f"{statistics.median(values):.{digits}f} ({min(values):.{digits}f} to {max(values):.{digits}f})"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runs", type=Path, nargs="+")
    options = parser.parse_args()

    groups, ships = collections.defaultdict(list), set()
    for path in options.runs:
        bench, rows = read_run(path)
        ships.add(json.dumps(bench["made"], sort_keys=True))
        for row in rows:
            groups[row["still"], row["name"], row["mode"]].append(row)
    require(len(ships) == 1, "The runs are of different ships")
    print(*ships)

    print("\n| View | Mode | Frame ms | fps | p99 ms | RAM GB | VRAM GB | State | n |\n|---|---|---|---|---|---|---|---|---|")
    for (still, name, mode), rows in groups.items():
        if still:
            times = [row["ms"] for row in rows]
            states = collections.Counter(row["state"] for row in rows)
            print(f"| {name} | {mode} | {show(times)} | {1000 / statistics.median(times):.1f} | {show([row['p99'] for row in rows], 1)} | "
                  f"{statistics.median(row['ram'] for row in rows):.2f} | {statistics.median(row['vram'] for row in rows):.2f} | "
                  f"{'; '.join(states)} | {len(rows)} |")
    print("\n| Step | Mode | Longest frame ms | Frames over 33 ms | Until the door moves ms | n |\n|---|---|---|---|---|---|")
    for (still, name, mode), rows in groups.items():
        if not still:
            wait = show([row["wait"] for row in rows], 0) if "wait" in rows[0] else ""
            print(f"| {name} | {mode} | {show([row['worst'] for row in rows], 0)} | {show([row['over33'] for row in rows], 0)} | {wait} | {len(rows)} |")


if __name__ == "__main__":
    main()
