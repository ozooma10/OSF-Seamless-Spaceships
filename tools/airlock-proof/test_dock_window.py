"""Check the docked airlock evidence independently of camera and lighting."""

import tempfile
import unittest
from copy import deepcopy
from pathlib import Path

from PIL import Image

from score_transition_room import check_dock, dock_window, endpoint_detail, placement


class EndpointTest(unittest.TestCase):
    def test_each_exit_and_the_settled_return_need_detail(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            detail = Image.new("L", (540, 226))
            for x in range(0, 540, 20):
                detail.paste(120, (x, 0, x + 10, 226))
            for side in ("A", "B"):
                detail.save(folder / f"walk-{side}-clear.png")
            self.assertFalse(endpoint_detail(folder)["passed"])
            detail.save(folder / "settled-ship.png")
            self.assertTrue(endpoint_detail(folder)["passed"])
            Image.linear_gradient("L").save(folder / "walk-A-clear.png")
            self.assertFalse(endpoint_detail(folder)["passed"])


def survey(*rows):
    return "\n".join("[Dock] " + " ".join(f"{key}={value}" for key, value in row.items()) for row in rows)


class DockWindowTest(unittest.TestCase):
    def setUp(self):
        self.connected = dict(home="FF01", owner="FF01", cell="A", inSpace="true", docked="true",
                              partner="00001001", linkA="BB", linkB="AA", tick="100")
        self.released = dict(self.connected, docked="false", partner="00000000", linkA="00000000", linkB="00000000", tick="200")
        self.result = dict(berth=dict(home="FF01", ship=dict(port="A", ref="AA"), station=dict(ref="BB")),
                           dockStates=[self.connected], undockAfter=100, undocked=self.released)

    def test_release_excluded_only_after_last_docked_sample(self):
        dropped = dict(self.connected, tick="50", docked="false", partner="00000000")
        log = survey(dropped, self.connected, self.released)
        self.assertEqual(dock_window(self.result, log), ([dropped, self.connected], True))

    def test_missing_boundary_or_release(self):
        self.assertEqual(dock_window(self.result, survey(self.released)), ([], False))
        self.assertEqual(dock_window(self.result, survey(self.connected)), ([self.connected], False))

    def test_stale_boarding_door_is_not_a_clean_release(self):
        self.released["linkB"] = "AA"
        self.assertFalse(dock_window(self.result, survey(self.connected, self.released))[1])

    def test_old_capture_has_no_release_result(self):
        del self.connected["tick"]
        self.assertEqual(dock_window({}, survey(self.connected)), ([self.connected], None))


class DockPairTest(unittest.TestCase):
    def setUp(self):
        self.berth = dict(home="FF001000", partner="00001001", orbit="00018343",
                          ship=dict(port="FF002000", ref="FF002010"), station=dict(port="00002001", ref="00002011"))
        ship = dict(home="FF001000", partner="00001001", cell="FF002000", owner="FF001000", inSpace="true",
                    galaxy="00018343", docked="true", landed="false", attached="true", space="true",
                    parent="00018343", stationParent="00007001", linkA="00002011", linkB="FF002010")
        station = dict(ship, cell="00002001", owner="00001001", parent="00007002", stationParent="00018343")
        room = dict(ship, cell="01000802", owner="00000000", parent="00007002", space="false")
        self.result = dict(berth=self.berth, control=dict(A=ship, B=station),
                           dockStates=[row.copy() for row in (ship, room, station, room, ship)],
                           stages={"walk-A-start": dict(observer=dict(A=dict(transition="01000802")))})
        self.log = "[Dock] mounted=FF002000\n" + survey(*self.result["dockStates"])

    def test_live_pair_and_legacy_control_owner(self):
        for legacy in (False, True):
            if legacy:
                del self.berth["partner"]
            report = check_dock(self.result, self.log)
            for flag in ("docked", "matchesStock", "originalDoorsLinked"):
                self.assertTrue(report[flag], (legacy, flag))
        del self.result["control"]["B"]["owner"]
        self.assertFalse(check_dock(self.result, self.log)["docked"])

    def test_invalid_pair_or_inconsistent_direct_control(self):
        for target, key, value, flag in (
                ("berth", "partner", "00000000", "docked"), ("berth", "partner", "FF001000", "docked"),
                ("berth", "partner", "00001004", "docked"), ("A", "owner", "00001001", "matchesStock"),
                ("B", "owner", "FF001000", "matchesStock"), ("B", "home", "FF001001", "docked"),
                ("A", "stationParent", "00018343", "matchesStock"), ("B", "parent", "00000000", "matchesStock"),
                ("A", "parent", "00007001", "matchesStock"), ("B", "galaxy", "00018344", "docked"),
                ("B", "linkA", "FF002010", "originalDoorsLinked"), ("A", "linkB", "00000000", "originalDoorsLinked")):
            with self.subTest(target=target, field=key, value=value):
                result = deepcopy(self.result)
                row = result["berth"] if target == "berth" else result["control"][target]
                row[key] = value
                self.assertFalse(check_dock(result, self.log)[flag])
        control = self.result["control"]
        control["A"], control["B"] = control["B"], control["A"]
        self.assertFalse(check_dock(self.result, self.log)["matchesStock"])

    def test_incomplete_or_duplicated_ports(self):
        self.berth["ship"]["ref"] = self.berth["station"]["ref"]
        self.assertFalse(check_dock(self.result, self.log)["originalDoorsLinked"])
        del self.berth["station"]["port"]
        self.assertFalse(check_dock(self.result, self.log)["matchesStock"])

    def test_one_bad_intermediate_reading_cannot_hide_between_checkpoints(self):
        for key, value, flag in (("stationParent", "00007002", "matchesStock"), ("parent", "00018343", "matchesStock"),
                                 ("partner", "00001003", "docked"), ("linkA", "00002012", "originalDoorsLinked")):
            with self.subTest(field=key):
                bad = dict(self.result["dockStates"][1], **{key: value})
                self.assertFalse(check_dock(self.result, self.log + "\n" + survey(bad))[flag])


class DockSystemTest(unittest.TestCase):
    def setUp(self):
        self.result = dict(
            berth=dict(home="FF001000", ship=dict(port="FF002000"), station=dict(port="00002001"), orbit="00018343"),
            control=dict(B=dict(cell="00002001", owner="00001001")),
            dockStates=[dict(cell="01000802", attached="true") for _ in range(2)],
            stages={"walk-A-start": dict(observer=dict(A=dict(transition="01000802")))})
        self.log = """[Dock] mounted=FF002000
[Dock] systemCapture from=FF002000 home=FF001000 partner=00001001 body=00003000 system=00004000 status=ready
[Dock] Retaining orbit for the chamber
[Room] PositionPlayer from=FF002000 duration=10ms returned=true to=01000802 z=0
[Dock] systemCall site=BBB vessel=00001001 requested=00004000 applied=00004000 status=observed
[Room] PositionPlayer from=01000802 duration=10ms returned=true to=00002001 z=0
[Dock] systemCapture from=00002001 home=FF001000 partner=00001001 body=00003000 system=00004000 status=ready
[Dock] Retaining orbit for the chamber
[Room] PositionPlayer from=00002001 duration=10ms returned=true to=01000802 z=0
[Dock] systemCall site=35E vessel=FF001000 requested=00005000 applied=00004000 status=corrected
[Room] PositionPlayer from=01000802 duration=10ms returned=true to=FF002000 z=0"""

    def check_status(self, log, expected):
        report = check_dock(self.result, log)["system"]
        self.assertEqual(report["status"], expected)
        self.assertEqual(report["passed"], expected == "corrected")

    def test_exercised_correction_after_mount_only(self):
        self.check_status("[Dock] systemCall status=ignored\n" + self.log, "corrected")
        self.check_status("[Dock] mounted=FF002000\n[Dock] Retaining orbit for the chamber", "missing")
        self.check_status(self.log.replace("[Dock] mounted=", ""), "missing")
        self.check_status(self.log.replace("status=ready", "", 1), "missing")
        self.check_status(self.log.replace("returned=true", "returned=false", 1), "mismatch")

    def test_correct_native_return_did_not_exercise_correction(self):
        log = self.log.replace("00005000", "00004000")
        self.check_status(log.replace("35E", "BBB").replace("corrected", "observed"), "unexercised")
        self.check_status(log.replace("corrected", "already-requested"), "unexercised")

    def test_rejection_and_missing_orbit(self):
        self.check_status(self.log.replace("ready", "no-body", 1), "rejected")
        self.check_status(self.log.replace("corrected", "partner-changed"), "rejected")
        self.check_status(self.log.replace("[Dock] Retaining orbit for the chamber", "", 1), "missing")
        self.result["dockStates"][0]["attached"] = "false"
        self.check_status(self.log, "mismatch")

    def test_wrong_leg_pair_system_or_call(self):
        for old, new in (("from=00002001", "from=FF002000"), ("partner=00001001", "partner=00001002"),
                         ("body=00003000", "body=00000000"), ("requested=00005000", "requested=invalid"),
                         ("body=00003000", "body=FFFFFFFF"), ("requested=00005000", "requested=00000000"),
                         ("system=00004000", "system=00004001"), ("vessel=FF001000", "vessel=FF001001"),
                         ("requested=00004000", "requested=00004001"), ("requested=00005000", "requested=00004000"),
                         ("applied=00004000 status=corrected", "applied=00005000 status=corrected")):
            with self.subTest(field=old):
                self.check_status(self.log.replace(old, new, 1), "mismatch")
        rows = self.log.splitlines()
        rows[1], rows[2] = rows[2], rows[1]
        self.check_status("\n".join(rows), "mismatch")


class PlacementTest(unittest.TestCase):
    def test_compare_both_vessels_with_wraparound(self):
        stock = dict(cell="A", shipPose="1,2,3,0,0,3.14159", stationPose="0,0,0,0,0,0")
        row = dict(stock, shipPose="1,2,3,0,0,-3.14159")
        self.assertTrue(placement({"A": stock}, [row])["matched"])
        for field, value in (("stationPose", "100,0,0,0,0,0"), ("shipPose", "1,2,3,0,0,1.6"),
                             ("stationPose", "missing")):
            self.assertFalse(placement({"A": stock}, [dict(row, **{field: value})])["matched"])
        self.assertIsNone(placement({}, [row]))
