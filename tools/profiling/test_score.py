import hashlib
import json
from pathlib import Path
import re
import struct
import tempfile
import unittest
import unittest.mock

import history
import score


class Scoring(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name)
        self.log = self.path / "logs" / score.LOG
        self.log.parent.mkdir()
        self.ini = self.path / (score.MOD + ".ini")
        self.ini.write_bytes(b"default")
        self.log.write_text(
            "[Config] Loaded\n[Hook] Installed\nRegistered BSService\n"
            "Approach PREMOUNT_OK kind=LandedVerticalBay attachMs=0.03\n"
            "DETACH_MANAGED ok=true ms=1.2 reason='approach walk-away'\n"
            "Approach PREMOUNT_OK kind=LandedVerticalBay attachMs=0.02\n"
            "Transition #1 COMPLETE landedExit=false totalMs=10.00 moveIntMs=8.00 moveExtMs=0.00 loadMenu=false fader=false\n"
            "Transition #1 SETTLED longestFrameMs=15.00\n"
            "Transition #2 COMPLETE landedExit=true totalMs=20.00 moveIntMs=0.00 moveExtMs=18.00 loadMenu=false fader=false\n"
            "Transition #2 SETTLED longestFrameMs=30.00\n", encoding="utf-8")
        loaded = dict(ShipObserver="a", OSFTestHarness="b", AutoStartSFSE="c")
        loaded[score.MOD] = "d"
        self.bench = dict(schema=2, mode="Release", route="Hatch", cpu="test", gpu=[], ram=1, prefs="abc", staged=loaded,
                          address="test", runtime="1.16.244.0", session=1, loaded=loaded, workload="test",
                          frequency=1000, ship=dict(cell=2, base=1, doorBase=1), rounds=1, seconds=4,
                          build=dict(ini=hashlib.sha256(b"default").hexdigest().upper(), hashes=loaded, revision="test"))
        for filename, key in (("ShipRoute.ps1", "workload"), ("Test-ShipPerformance.ps1", "runner")):
            (self.path / filename).write_bytes(b"scenario")
            self.bench[key] = hashlib.sha256(b"scenario").hexdigest().upper()
        self.json_file("result.json", dict(outcome="passed", message="", temporaryCleanup=dict(status="removed"),
                                           bench=self.bench))
        self.json_file("fixture.json", dict(files=[dict(sha256="save")]))
        self.json_file("session.json", dict(pid=1))
        self.raw = self.path / "ShipObserver.bin"
        self.approach = [("idle", 0), ("far", 0), ("approach", 0), ("near", 0), ("depart", 0), ("approach", 1)]
        self.write_windows(self.approach + [("board", 1), ("interior", 0), ("exit", 1)])

    def write_windows(self, steps):
        self.events = [dict(kind="input", name="status", data=dict(clientWidth=1920, clientHeight=1049))]
        for i, (name, index) in enumerate(steps):
            start = 5000*i+500
            markers = dict(round=index)
            for key, t in [("before", start), ("after", start+4000)]:
                inside = name in ("interior", "arrival") or (name, key) in (("board", "after"), ("exit", "before"))
                markers[key] = dict(qpc=t, tick=t, cell=2 if inside else 1, cpuMs=t, privateBytes=0, workingSet=0)
            for kind in ("start", "window"):
                self.events.append(dict(kind=kind, name=name, data=markers))
        self.events.append(dict(kind="input", name="release", data=dict(ok=True, released=True,
                                ownedHeldInputs=0, pid=1, clientWidth=1920, clientHeight=1049)))
        self.write_events()
        ticks = 500 * len(steps)
        self.raw.write_bytes(struct.pack("<i60x", ticks) +
                             b"".join(score.EVENT.pack(t, 0, 0) for t in range(10, ticks*10+1, 10)))

    def json_file(self, name, data):
        (self.path / name).write_text(json.dumps(data), encoding="utf-8")

    def write_events(self):
        (self.path / "events.jsonl").write_text("\n".join(map(json.dumps, self.events)), encoding="utf-8")

    def test_normal(self):
        run = score.score(self.path)
        self.assertEqual(run["windows"]["near.0"]["tickMs"]["n"], 400)
        self.assertEqual(run["windows"]["near.0"]["tickMs"]["p95"], 10)
        self.assertEqual(run["timing"]["board.totalMs"]["p50"], 10)
        self.assertEqual(run["problems"], [])
        self.assertEqual(score.summary(list(range(1, 101)))["p95"], 95)

    def test_marathon_observation(self):
        def point(t, forward, side, state):
            return (t, (forward + 8192) << 18 | (side + 8192) << 4 | state)
        records = [point(i, -4100, 2200, 3) for i in range(20)]
        records.extend([point(20, 970, -12, 11), (21, 7)])
        lap = score.course_samples(records, 0, 19)
        self.assertEqual(lap[0], (0, -41, 22, 3))
        self.assertEqual(score.course_samples(records, 0, 21)[-2], (20, 9.7, -0.12, 11))
        with self.assertRaisesRegex(ValueError, "Missing bay"):
            score.course_samples(records + [(22, 0)], 0, 22)

    def test_marathon_frame_probe(self):
        path = self.path / "frames.bin"
        def write(pid):
            path.write_bytes(struct.pack("<8Iqq", 0x31524650, pid, 1, 4, 0, 0, 1, 0, 1000, 1) +
                             b"".join(struct.pack("<qqIIIi", t, t+1, 1, 0, 0, 0) for t in (10, 20, 80, 90)))
        write(1)
        stamps = score.read_presents(self.path, self.bench)
        self.assertEqual(score.intervals(stamps, 25, 85, 1000)["over50"], 1)
        with self.assertRaisesRegex(ValueError, "span"):
            score.intervals(stamps, 15, 95, 1000)
        write(2)
        with self.assertRaisesRegex(ValueError, "frame probe"):
            score.read_presents(self.path, self.bench)

    def test_marathon_keyboard_requires_sprint_and_activation(self):
        (self.path / "MarathonInput.cs").write_bytes(b"driver")
        self.bench["keyboard"] = hashlib.sha256(b"driver").hexdigest().upper()
        keys = dict(pid=1, forward=110, sprint=120, use=150, released=200)
        events = [dict(name="board", kind="course-input", data=keys)]

        def verify():
            score.verify_course_input(self.path, self.bench, events, {"board": 100}, {"board": 210})

        verify()
        for key in ("sprint", "use", "released", "pid"):
            original = keys[key]
            keys[key] = 0
            with self.assertRaises(ValueError):
                verify()
            keys[key] = original
        events.append(dict(kind="command", name="player.forceav speedmult 165"))
        with self.assertRaisesRegex(ValueError, "Scripted"):
            verify()

    def marathon_run(self, *, retry=False, drift_cm=0, pushback_cm=0, request_m=10.6):
        self.bench.update(route="Marathon", shipList="00055FBF", ship=dict(base="000F2C63", doorBase="001721E1"))
        self.log.write_text(f"Approach PREMOUNT_OK kind=LandedHorizontalBay dist={request_m:.1f}m attachMs=0.02\n"
                            "Bay PROMOTE_PREMOUNT\n"
                            "Bay CROSSED dir=BoardDoor atSeam=true\n"
                            "Transition #1 COMPLETE landedExit=false totalMs=12 moveIntMs=10 moveExtMs=0 loadMenu=false fader=false\n"
                            "Transition #1 SETTLED longestFrameMs=15\n")
        events, rows = [], []
        legs = [("front", 100, 600), ("starboard", 700, 1200), ("stern", 1300, 1800),
                ("port", 1900, 2400), ("board", 3000, 6000)]
        if retry:
            legs.append(("recovery", 7000, 8000))
        for leg, start, end in legs:
            events.extend([dict(name=leg, kind="course-start", data=dict(qpc=start)),
                           dict(name=leg, kind="course-end", data=dict(qpc=end))])
        for t in range(10, 8500, 10):
            x, y, state = 1000, 0, 3
            if t < 3000:
                x = -4100 if 1200 <= t <= 1800 else 1000
                y = -2200 if t <= 200 or t >= 1800 else 2200 if t >= 500 else 0
            elif t < 7000:
                x = max(60, 1600 - (t-3000)*8//10)
                state = 3 if t < 3800 else 11 if t < 4600 else 9
                if t == 4900:
                    y = drift_cm
                if t in (4960, 4970):
                    x += pushback_cm * (t - 4950) // 20
                if not retry and t >= 5000:
                    x, y, state = -8192, -8192, 7
            else:
                x, state = 400, 9 if t < 7500 else 7
            bits = (x+8192) << 18 | (y+8192) << 4 | state
            rows.append(score.EVENT.pack(t, bits, 0))
        self.raw.write_bytes(struct.pack("<i60x", len(rows)) + b"".join(rows))
        presents = [t for t in range(10, 8500, 10) if t not in (3800, 3880, 3890)]
        with unittest.mock.patch.object(score, "read_presents", return_value=presents):
            return score.score_course(self.path, self.bench, events)

    def test_request_and_mount_are_separate_from_the_largest_nearby_gap(self):
        result = self.marathon_run()
        self.assertEqual((result["requestMeters"], result["requestMs"]), (10.6, 0.02))
        self.assertEqual((result["mountedMeters"], result["mountTickMs"], result["mountPresentMs"]), (9.6, 10, 20))
        self.assertEqual(result["windows"]["Mount ±250 ms"]["presentMs"]["max"], 30)
        self.assertIn("outside the 12 m", self.marathon_run(request_m=12.1)["problems"][0])

    def test_marathon_retry_does_not_pass(self):
        result = self.marathon_run(retry=True)
        self.assertIn("Open-door retry", result["windows"])
        self.assertEqual(result["problems"], ["Straight run ended outside the ship"])

    def test_ramp_control_measures_drift_without_opening_the_door(self):
        (self.path / "MarathonInput.cs").write_bytes(b"driver")
        self.bench.update(mode="Control", shipList="00055FBF", ship=dict(base="000F2C63", doorBase="001721E1"),
                          keyboard=hashlib.sha256(b"driver").hexdigest().upper())
        keys = dict(pid=1, forward=110, sprint=300, use=0, released=1950)
        events = [dict(name="ramp", kind="course-start", data=dict(qpc=100)),
                  dict(name="ramp", kind="course-input", data=keys),
                  dict(name="ramp", kind="course-end", data=dict(qpc=2000))]
        points = [(t, ((8192+max(200, 1600-(t-100)*8//10)) << 18) |
                   ((8192+(16 if t > 1100 else 0)) << 4) | 3) for t in range(100, 2010, 10)]
        with unittest.mock.patch.object(score, "read_trace", return_value={"tick": points}), \
             unittest.mock.patch.object(score, "read_presents", return_value=list(range(0, 2100, 10))):
            result = score.score_course(self.path, self.bench, events)
            self.assertEqual((result["speed"], result["driftMeters"]), (8, 0.16))
            keys["use"] = 1800
            with self.assertRaisesRegex(ValueError, "Unexpected door press"):
                score.score_course(self.path, self.bench, events)

    def test_walk_in_course_matches_ship_and_door(self):
        courses = json.loads(Path(__file__).with_name("BayCourses.json").read_text())
        self.bench.update(shipList="00055FBA", course=courses["00055FBA"],
                          ship=dict(base="000F31CB", doorBase="0016C025"))
        self.assertEqual(score.boarding_course(self.bench)["name"], "Warwolf")
        self.bench["ship"]["doorBase"] = "001721E1"
        with self.assertRaisesRegex(ValueError, "Wrong ship or bay"):
            score.boarding_course(self.bench)
        self.bench["shipList"] = "00055FBC"
        with self.assertRaisesRegex(ValueError, "changed walk-in course"):
            score.boarding_course(self.bench)

    def test_marathon_sideways_shove_fails_even_when_player_boards(self):
        self.assertEqual(self.marathon_run(drift_cm=10)["problems"], [])
        for drift in (-11, 96):
            result = self.marathon_run(drift_cm=drift)
            self.assertEqual(result["driftMeters"], abs(drift) / 100)
            self.assertEqual(result["doorDriftMeters"], abs(drift) / 100)
            self.assertEqual(result["problems"], ["Straight run strayed over 10 cm from the doorway centerline"])

    def test_marathon_pushback_accumulates_across_updates(self):
        self.assertEqual(self.marathon_run(pushback_cm=10)["problems"], [])
        result = self.marathon_run(pushback_cm=12)
        self.assertEqual(result["pushbackMeters"], 0.12)
        self.assertEqual(result["problems"], ["Straight run moved backward over 10 cm"])

    def test_kinds(self):
        header = Path(__file__).with_name("Trace.h").read_text(encoding="utf-8")
        names = re.findall(r"\bk([A-Z]\w*)", header[header.index("enum class Kind"):header.index("struct Event")])
        self.assertEqual([re.sub(r"(?<!^)(?=[A-Z])", "_", name).lower() for name in names], score.KINDS)

    def test_thresholds(self):
        self.log.write_text(self.log.read_text().replace("15.00", "101.00").replace("30.00", "60.00"))
        run = score.score(self.path)
        self.assertEqual(len(run["problems"]), 1)
        self.assertEqual(len(run["review"]), 1)

    def test_truncated(self):
        self.raw.write_bytes(self.raw.read_bytes()[:-16])
        with self.assertRaisesRegex(ValueError, "Truncated"):
            score.score(self.path)

    def test_archived_baseline(self):
        run = score.score(self.path)
        archive = self.path / "history"
        saved = score.save_baseline(archive, run)
        loaded = json.loads(saved.read_text(encoding="utf-8"))
        self.assertEqual(loaded, run)
        self.assertFalse(any(d["review"] for d in score.comparison(run, loaded).values()))
        with self.assertRaises(FileExistsError):
            score.save_baseline(archive, run)

    def test_unsafe_comparisons(self):
        old = score.score(self.path)
        for key in ("mode", "route", "prefs", "fixture", "runtime", "scenario", "models", "effectiveIni"):
            new = score.score(self.path)
            new["bench"][key] = "changed"
            with self.assertRaisesRegex(ValueError, "Incomparable"):
                score.comparison(new, old)

    def test_cleanup_blocked(self):
        self.json_file("result.json", dict(outcome="passed", message="", temporaryCleanup=dict(status="deferred")))
        with self.assertRaisesRegex(ValueError, "cleanup"):
            score.score(self.path)

    def test_mutated_route(self):
        (self.path / "ShipRoute.ps1").write_bytes(b"different")
        with self.assertRaisesRegex(ValueError, "Changed capture source"):
            score.score(self.path)

    def test_missing_marker(self):
        self.events.pop(-2)
        self.write_events()
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            score.score(self.path)

    def test_bay_residency(self):
        window = dict(before=dict(qpc=100), after=dict(qpc=1100))
        gpu = dict(before=dict(qpc=50, engines={"3d": 500}),
                   after=dict(qpc=1150, engines={"3d": 5500500}, dedicatedBytes=2**30))
        samples = [(90, 2), (100, 3), (500, 3), (1100, 3), (1101, 2)]
        self.assertEqual(score.check_bay_window("detached", window, samples, gpu, 1000),
                         dict(gpu3dPct=50, dedicatedMiB=1024))
        for invalid in (0, 1, 2):
            samples[2] = (500, invalid)
            with self.subTest(state=invalid), self.assertRaisesRegex(ValueError, "Wrong door"):
                score.check_bay_window("detached", window, samples, gpu, 1000)
        gpu["after"]["qpc"] = 1099
        with self.assertRaisesRegex(ValueError, "GPU sample"):
            score.check_bay_window("closed", window, [(500, 2)], gpu, 1000)

    def test_residency_orders(self):
        for closed_only, orders in [
                (False, ["OCD", "CDO", "DOC", "ODC", "COD", "DCO"]),
                (True, ["CD", "DC", "CD", "DC"])]:
            bench = dict(route="Residency", rounds=len(orders), closedOnly=closed_only)
            names = dict(O="openBay", C="closed", D="detached")
            markers = [("idle", 0)] + [(names[c], i) for i, order in enumerate(orders, 1) for c in order]
            events = [dict(kind=k, name=n, data=dict(round=r, before={}))
                      for n, r in markers for k in ("start", "window")]
            self.assertEqual(len(score.capture_windows(events, bench)), len(markers))
            with self.assertRaisesRegex(ValueError, "Incomplete"):
                score.capture_windows(events[:-2], bench)

    def test_switch_peaks_include_work_after_the_mount(self):
        samples = [(t, 3 if 500 <= t < 1300 else 2) for t in range(0, 2000, 10)
                   if t not in (500, 1340, 1350, 1360)]
        result = score.bay_switch_gaps(samples, 1000)
        self.assertEqual(result["detach.peakGapMs"]["max"], 20)
        self.assertEqual(result["remount.peakGapMs"]["max"], 40)

    def test_ladder_input(self):
        bench = dict(route="Ladder", session=1)
        data = dict(vk=87, holdMs=700, ok=True, released=True, keyDownAfter=False,
                    foreground=True, foregroundPid=1, pid=1)
        events = [self.events[0], dict(kind="start", name="board", data=dict(round=1)),
                  dict(kind="input", name="key", data=data),
                  dict(kind="window", name="board", data=dict(round=1)), self.events[-1]]
        score.verify_input(events, bench)
        self.assertEqual(bench["holds"], {"board.1": 1})
        for key, invalid in (("foregroundPid", 2), ("keyDownAfter", True), ("vk", 83)):
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, "ladder input"):
                score.verify_input([*events[:2], dict(events[2], data={**data, key: invalid}), *events[3:]], bench)

    def test_resized_client(self):
        self.events[0]["data"]["clientWidth"] = 2560
        self.write_events()
        with self.assertRaisesRegex(ValueError, "Game client changed"):
            score.score(self.path)

    def test_missing_release(self):
        with self.assertRaisesRegex(ValueError, "input cleanup"):
            score.verify_input(self.events[:-1], self.bench)

    def test_missing_settling(self):
        self.log.write_text(self.log.read_text().replace("#2 SETTLED", "#1 SETTLED"))
        with self.assertRaisesRegex(ValueError, "settling"):
            score.score(self.path)

    def test_packaged_hatch(self):
        normal = score.score(self.path)
        log = "[Config] Loaded ladderClimb=false\n[Hook] Installed\n" + "\n".join(
            line for line in self.log.read_text().splitlines() if " COMPLETE " in line)
        self.log.write_text(log)
        with self.assertRaisesRegex(ValueError, "frame-pump"):
            score.score(self.path)
        self.bench["build"]["target"] = "release"
        self.json_file("result.json", dict(outcome="passed", message="", temporaryCleanup=dict(status="removed"),
                                           bench=self.bench))
        run = score.score(self.path)
        self.assertEqual(run["timing"]["exit.totalMs"]["p50"], 20)
        self.assertIsNone(run["moves"][0]["settleMs"])
        self.assertNotIn("board.settleMs", run["timing"])
        self.assertIn("omits", score.report(run))
        with self.assertRaisesRegex(ValueError, "release target"):
            score.comparison(run, normal)
        self.log.write_text(log.replace("totalMs=20.00", "totalMs=105.00"))
        self.assertEqual(score.score(self.path)["problems"], ["Over 100 ms on #2"])
        self.log.write_text(log.replace("#2 COMPLETE", "#3 COMPLETE"))
        with self.assertRaisesRegex(ValueError, "completion"):
            score.score(self.path)

    def bay_run(self, packaged):
        self.bench.update(route="Bay", shipList="00055FBF", rounds=2)
        self.bench["ship"].update(base="000F2C63", doorBase="001721E1")
        if packaged:
            self.bench["build"]["target"] = "release"
        self.json_file("result.json", dict(outcome="passed", message="", temporaryCleanup=dict(status="removed"),
                                           bench=self.bench))
        trip = ["open", "hold", "board", "arrival", "exit", "depart"]
        self.write_windows(self.approach + [(name, 1) for name in trip] +
                           [(name, 2) for name in ["approach"] + trip])
        if packaged:
            prefix = "[Config] Loaded walkThrough=true\n[Hook] Installed\n"
            pair = "\n".join(line for line in self.log.read_text().splitlines() if " COMPLETE " in line)
        else:
            prefix, moves = self.log.read_text().split("Transition #1 COMPLETE")
            pair = ("Bay OPEN_HOLD dir=BoardDoor\nBay CROSSED dir=BoardDoor\nBay CROSSED dir=ExitDoor\n"
                    "reason='return bay Door B auto-close'\nTransition #1 COMPLETE" + moves)
        log = prefix + pair + "\n" + pair.replace("#1", "#3").replace("#2", "#4")
        self.log.write_text(log)
        return log

    def test_debug_bay(self):
        log = self.bay_run(packaged=False)
        self.assertEqual(score.score(self.path)["timing"]["board.settleMs"]["n"], 2)
        self.log.write_text(log.replace("Bay CROSSED dir=ExitDoor", "Bay CROSSED dir=BoardDoor", 1))
        with self.assertRaisesRegex(ValueError, "Missing bay"):
            score.score(self.path)

    def test_packaged_bay(self):
        log = self.bay_run(packaged=True)
        run = score.score(self.path)
        self.assertEqual(run["timing"]["board.totalMs"]["n"], 2)
        self.assertEqual(run["timing"]["exit.peakGapMs"]["n"], 2)
        self.assertEqual(run["problems"], [])
        self.log.write_text(log.replace("walkThrough=true", "walkThrough=false"))
        with self.assertRaisesRegex(ValueError, "packaged bay fixture"):
            score.score(self.path)
        self.log.write_text(log.rsplit("\n", 1)[0])
        with self.assertRaisesRegex(ValueError, "transition count"):
            score.score(self.path)
        self.log.write_text(log)
        for name, cell in [("open", 2), ("exit", 3)]:
            markers = next(e["data"] for e in self.events if e["name"] == name and e["data"]["round"] == 2)
            markers["after"]["cell"] = cell
            self.write_events()
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "Wrong bay cells"):
                score.score(self.path)
            markers["after"]["cell"] = 1

    def test_comparison(self):
        old, new = score.score(self.path), score.score(self.path)
        new["bench"]["loaded"]["ShipObserver"] = "other"
        with self.assertRaisesRegex(ValueError, "ShipObserver"):
            score.comparison(new, old)
        new = score.score(self.path)
        new["windows"]["far.0"]["tickMs"]["p95"] = 12
        new["comparison"] = score.comparison(new, old)
        new["baseline"] = old["id"]
        delta = new["comparison"]["far.0.tickP95Ms"]
        self.assertEqual(delta["percent"], 20)
        self.assertTrue(delta["review"])
        self.assertIn("Review far.0.tickP95Ms", score.report(new))
        new["bench"]["cpu"] = "other"
        with self.assertRaisesRegex(ValueError, "cpu"):
            score.comparison(new, old)

    def test_phase_table(self):
        run = score.score(self.path)
        self.assertEqual(history.phase_table(run), "")
        run["allUs"]["position_hook"] = score.summary([15000, 16500])
        for key in ("board.1", "exit.1"):
            run["windows"][key]["us"] = {"position_hook": score.summary([15000])}
        run["windows"]["exit.1"]["us"]["exit_sleep"] = score.summary([1400, 1600, 1900])
        table = history.phase_table(run)
        self.assertIn("4.900", table)
        self.assertIn("—", table)
        self.assertNotIn("Game wait", table)
        self.assertNotIn("near.0", table)

    def test_history(self):
        old, run = score.score(self.path), score.score(self.path)
        old["id"] = "20261226-122200-123-Ship-Hatch-Release"
        run["id"] = "20261226-125839-389-Ship-Hatch-Release"
        run["windows"]["far.0"]["tickMs"]["p95"] = 12
        run["problems"] = ["<diagnostic>"]
        doc = history.history([run, old])
        self.assertEqual(doc.count("<details>"), 2)
        self.assertIn("Changes from first matching record 2026-12-26 12:22:00 UTC", doc)
        self.assertIn("+20.0%", doc)
        self.assertIn("&lt;diagnostic&gt;", doc)
        run["bench"]["cpu"] = "other"
        self.assertNotIn("Changes from first matching record", history.history([run, old]))


if __name__ == "__main__":
    unittest.main()
