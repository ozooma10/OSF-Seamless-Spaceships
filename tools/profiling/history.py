"""Build a stand-alone, offline view of the archived ship benchmark records."""
import argparse
from datetime import datetime
from html import escape
import json
from pathlib import Path

import score


STYLE = """
*{box-sizing:border-box}
body{margin:0;background:#10161c;color:#edf1f5;font:15px/1.55 system-ui,sans-serif}
main{max-width:1160px;margin:auto;padding:36px 24px 72px}
h1,h2,h3,p{margin:0 0 10px} h1{font-size:clamp(28px,5vw,48px);line-height:1.15;letter-spacing:-.04em}
h2{margin-top:34px} h3{font-size:16px;margin-top:22px}
p,small,th{color:#b4c2cf} p{max-width:84ch} small{font-size:13px}
b{color:#99e2d0} strong{color:#ffab90}
details{border:1px solid #33404d;border-radius:8px;margin-top:10px;background:#19232d}
summary{display:grid;grid-template-columns:1.1fr 1fr 1fr;align-items:center;gap:18px;padding:16px;cursor:pointer}
summary:hover,summary:focus-visible{background:#202d38} summary div:first-child:before{content:"+ ";color:#99e2d0}
details[open] summary div:first-child:before{content:"− "}
section{padding:0 16px 16px}
.bar{display:block;height:5px;margin-top:6px;background:#364658}
.bar i{display:block;height:100%;background:#81cfbf}
.bar i.high{background:#ffab90}
.scroll{overflow:auto}
table{border-collapse:collapse;min-width:660px;width:100%;white-space:nowrap;font-size:14px}
th,td{text-align:right;border-bottom:1px solid #33404d;padding:5px 8px;font-variant-numeric:tabular-nums}
th:first-child,td:first-child{text-align:left} th{font-weight:500}
@media(max-width:720px){main{padding:24px 12px}summary{grid-template-columns:1fr;gap:10px}}
"""


def table(headers, rows):
    def row(tag, cells):
        return "<tr>" + "".join(f"<{tag}>{escape(str(cell))}</{tag}>" for cell in cells) + "</tr>"
    return ('<div class="scroll"><table><thead>' + row("th", headers) + "</thead><tbody>" +
            "".join(row("td", cells) for cells in rows) + "</tbody></table></div>")


def peak(run, direction):
    stats = run["timing"][direction + ".peakGapMs"]
    value = stats["p50"]
    style = "high" if value > 50 else ""
    return (f'<div>{direction.capitalize()} &nbsp; <b>{value:.2f} ms</b> '
            f'<small>max {stats["max"]:.2f}</small>'
            f'<span class="bar"><i class="{style}" style="width:{min(100, 2 * value):.2f}%"></i></span></div>')


def timestamp(run):
    start = datetime.strptime(run["id"][:19], "%Y%m%d-%H%M%S-%f")
    return start.strftime("%Y-%m-%d %H:%M:%S UTC")


def phase_table(run):
    if "position_hook" not in run["allUs"]:
        return ""
    phases = {"position_hook": "Hook", "position_engine": "Original call", "switch_interior": "Interior switch",
              "finalize": "Finalize", "docked_probe": "Dock check", "exit_ready": "Readiness",
              "attach_loads": "Attach", "exit_sleep": "Sleep", "game_wait": "Game wait"}
    actions = {"station", "return", "board", "exit"}
    windows = {k: w["us"] for k, w in run["windows"].items() if k.partition(".")[0] in actions}
    active = [key for key in phases if any(key in us for us in windows.values())]

    def duration(us, key):
        if key not in us:
            return "—"
        return f'{us[key]["mean"] * us[key]["n"] / 1000:.3f}'

    return ("<h3>Transition phases in ms per action window</h3>"
            "<p>Each column sums calls to one timer. The original call includes nested hooks, switches and waits. "
            "Adding columns would double count time. A dash means no recorded call.</p>" +
            table(["Window", *(phases[key] for key in active)],
                  [(k, *(duration(us, key) for key in active)) for k, us in windows.items()]))


def details(run, previous):
    b = run["bench"]
    directions = ("station", "return") if b["route"] == "Dock" else ("board", "exit")
    flag = " <strong>Failed</strong>" if run["problems"] else (" · Review" if run["review"] else "")
    mode = "Packaged" if score.packaged_target(b) else b["mode"]
    out = [f'<details><summary><div>{escape(mode)}{flag}<br><small>{timestamp(run)}'
           f' · {escape(b["build"]["revision"][:7])}</small></div>',
           *(peak(run, direction) for direction in directions), "</summary><section>"]
    if run["problems"]:
        out.append("<strong>" + escape(" · ".join(run["problems"])) + "</strong>")
    if run["review"]:
        gaps = sum(w["over50"] for w in run["windows"].values())
        if gaps:
            out.append(f'<p>{gaps} game-thread interval{"s" if gaps != 1 else ""} exceeded 50 ms.</p>')
        for flag in run["review"]:
            if flag.startswith("Over 50 ms"):
                out.append("<p>" + escape(flag) + "</p>")
    trips = int(b["rounds"])
    width, height = map(int, b["clientPx"])
    out.append(f'<p>{escape(b["cpu"].strip())} · Starfield {escape(b["runtime"])} · {width} × {height} · '
               f'{trips} round trip{"s" if trips != 1 else ""}</p>')
    for old in previous:
        try:
            changes = score.comparison(run, old)
        except ValueError:
            continue
        out.append("<h3>Changes from first matching record " + timestamp(old) + "</h3>")
        out.append(table(["Metric", "Baseline", "Current", "Difference", "Change", "Flag"],
                         [(k, d["previous"], d["current"], f'{d["delta"]:+.3f}',
                           f'{d["percent"]:+.1f}%' if d["percent"] is not None else "—",
                           "Review" if d["review"] else "") for k, d in changes.items()]))
        break
    if run["moves"]:
        out.append("<h3>Transfer and recovery in ms</h3>")
        out.append(table(["Direction", "Total", "Interior move", "Exterior move", "Worst settling", "Load or fade"],
                         [(m["direction"], m["totalMs"], m["insideMs"], m["outsideMs"],
                           m["settleMs"] if m["settleMs"] is not None else "—",
                           "Yes" if m["loading"] else "No") for m in run["moves"]]))
    out.append("<h3>Game-thread intervals in ms and process costs</h3>")
    out.append(table(["Window", "N", "Median", "p95", "p99", "Max", ">50", "Cores", "Private MiB", "Resident MiB"],
                     [(k, w["tickMs"]["n"], *(f'{w["tickMs"][field]:.2f}' for field in ("p50", "p95", "p99", "max")),
                       w["over50"], w["cores"], w["privateMiB"], w["residentMiB"]) for k, w in run["windows"].items()]))
    if run["allUs"]:
        out.append(phase_table(run))
        out.append("<h3>Inclusive profiling scopes in µs</h3>")
        out.append(table(["Scope", "N", "Mean", "Median", "p95", "p99", "Max"],
                         [(k, s["n"], s["mean"], s["p50"], s["p95"], s["p99"], s["max"])
                          for k, s in run["allUs"].items()]))
    return "".join(out) + "</section></details>"


def history(runs):
    pages = [f"""<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Ship benchmark history</title><style>{STYLE}</style><main>
<b>OSF SEAMLESS SPACESHIPS</b><h1>Ship benchmark history</h1>
<p>Each bar shows the median of the longest game-thread intervals in each action window.
Bars stop at 50 ms. The maximum includes four seconds of recovery. Lower is better.</p>
<p>Control runs omit the mod. Release uses the normal DLL. Profile adds private timers.
Packaged uses the shipping DLL, which omits settling diagnostics.
Intervals can include missed callbacks and do not measure displayed FPS.</p>
<p>Expand a run for transfer times, process costs and changes from the earliest compatible record.
Compare within a matching mode, workload and environment. Timed scopes overlap.</p>"""]
    for route in ("Hatch", "Bay", "Dock", "Ladder"):
        group = sorted((r for r in runs if r["bench"]["route"] == route), key=lambda r: r["id"])
        if group:
            pages.append(f"<h2>{route}</h2>")
            for i, run in enumerate(group):
                pages.append(details(run, group[:i]))
    return "\n".join(pages) + "</main></html>\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    records = [json.loads(p.read_text(encoding="utf-8")) for p in args.archive.glob("*-Ship-*.json")]
    if not records:
        parser.error("No archived ship measurements")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    with args.out.open("x", encoding="utf-8") as output:
        output.write(history(records))
