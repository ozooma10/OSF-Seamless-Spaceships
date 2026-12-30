"""An intentional undock must never hide a broken return."""

import tempfile
import unittest
from pathlib import Path

from PIL import Image

from score_transition_room import dock_window, endpoint_detail, placement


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
                              partner="00012894", linkA="BB", linkB="AA", tick="100")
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


class PlacementTest(unittest.TestCase):
    def test_compare_both_vessels_with_wraparound(self):
        stock = dict(cell="A", shipPose="1,2,3,0,0,3.14159", stationPose="0,0,0,0,0,0")
        row = dict(stock, shipPose="1,2,3,0,0,-3.14159")
        self.assertTrue(placement({"A": stock}, [row])["matched"])
        for field, value in (("stationPose", "100,0,0,0,0,0"), ("shipPose", "1,2,3,0,0,1.6"),
                             ("stationPose", "missing")):
            self.assertFalse(placement({"A": stock}, [dict(row, **{field: value})])["matched"])
        self.assertIsNone(placement({}, [row]))
