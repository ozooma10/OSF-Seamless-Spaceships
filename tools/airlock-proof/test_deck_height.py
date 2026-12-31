"""Small observer traces. All coordinates are local metres, as in RoomObserver.log."""

import unittest

from deck_height import check_deck


SHIP, ROOM, STATION = "FF001111", "04000802", "002AB8F0"


def fixture():
    station = dict(port=STATION, ref="0021400B", vessel="002AB7CF", base="00169FAB",
                   x="46.0000", y="43.9000", z="2.0000", yaw="4.712389")
    kit = dict(mounted=STATION, vessel=station["vessel"], x=46, y=39.3, z=2, yaw=3.141593)
    game = dict(cellFormId=int(STATION, 16), loaded=True, snapshotStale=False,
                position=dict(x=46, y=42.75, z=2.01))
    return dict(runtime="1.16.244.0",
                hashes={"OSFDockedRoom.esm": "430B452A49D7A30850DE3E7E1E926A67979531A00003B6DFE656440C1777142A"},
                berth=dict(ship=dict(port=SHIP), station=station, partner=station["vessel"]),
                control=dict(B=dict(owner=station["vessel"], cell=STATION)),
                kits=dict(B=kit), stages={"control-B": dict(game=game),
                                         "walk-A-start": dict(observer=dict(A=dict(transition=ROOM)))})


def trace(*, landing=.0517, hold=.0517, peak=.0684, tail=.0252, clear=.0100, returned=.0100,
          y=-2.856, x=0, outbound=None):
    lines = [f"[Room] cell={STATION} z=1", f"[Dock] mounted={STATION}", f"[Dock] mounted={SHIP}"]

    def transfer(origin, destination, z=0, x=0, y=0):
        lines.append(f"[Room] PositionPlayer from={origin} returned=true to={destination} z={z} x={x} y={y}")

    visit = []

    def sample(cell, y=0, z=0):
        if not visit or visit[-1][0] != cell:
            visit.clear()
        visit.append((cell, z))
        values = [v for _, v in visit]
        lines.append(f"[Room] cell={cell} x=0 y={y} z={z} zMin={min(values)} zMax={max(values)} row={len(visit)}")

    sample(SHIP)
    transfer(SHIP, ROOM)
    sample(ROOM)
    transfer(ROOM, STATION, landing, x, y)
    sample(STATION, y, hold)
    lines.append(f"[Room] Walk begin y={y} target=1.55")
    if outbound is None:
        outbound = [(-2.75, peak), (-2.35, tail), (-2.05, clear)]
    for position, height in outbound:
        sample(STATION, position, height)
    lines.append("[Room] Walk end y=1.65 timeout=false")
    sample(STATION, 1.65, clear)
    lines.append("[Room] Walk begin y=1.65 target=-1.15")
    sample(STATION, -1.2, returned)
    lines.append("[Room] Walk end y=-1.2 timeout=false")
    transfer(STATION, ROOM)
    sample(ROOM)
    transfer(ROOM, SHIP)
    sample(SHIP)
    return "\n".join(lines)


class DeckHeightTest(unittest.TestCase):
    def test_known_stock_rise_preserves_raw_range(self):
        result = fixture()
        result["floorRange"] = dict(min=0, max=.0684)
        score = check_deck(result, trace())
        self.assertTrue(score["passed"], score)
        self.assertEqual(score["status"], "stock-relief")
        self.assertEqual(score["rawMm"], [0, 68.4])
        self.assertLess(abs(score["transfers"][1]["errorMm"]), .1)
        self.assertEqual(score["motionSamples"], dict(crest=1, descent=1))
        self.assertLess(score["maxObservedErrorMm"], 1)
        result["floorRange"]["max"] = .09
        self.assertFalse(check_deck(result, trace())["passed"])

    def test_check_native_return_and_stationary_position_separately(self):
        for key in ("landing", "hold"):
            for z in (0, .010, .041, .062):
                with self.subTest(key=key, z=z):
                    score = check_deck(fixture(), trace(**{key: z}))
                    self.assertEqual(score["status"], "height-error")
                    self.assertEqual(score["violation"]["phase"], "transfer" if key == "landing" else "deck")

    def test_motion_tolerance_only_on_outbound_strip(self):
        self.assertTrue(check_deck(fixture(), trace(peak=.079))["passed"])
        for case in (dict(peak=.085), dict(peak=.010), dict(tail=-.006), dict(tail=.071),
                     dict(clear=.04), dict(returned=.04), dict(clear=.020), dict(returned=0)):
            with self.subTest(case=case):
                self.assertEqual(check_deck(fixture(), trace(**case))["status"], "height-error")
        # A new 40 mm step is hidden beneath a running maximum of 68.4 mm.
        self.assertEqual(check_deck(fixture(), trace(returned=.04))["violation"]["errorMm"], 30)

    def test_mounted_walks_near_the_edge_of_the_stock_range(self):
        # Two paths measured without crossing a cell in 20261230-223950-370.
        # Only the station samples are real. Round to observer precision.
        for y, z, path, worst in [
            (-2.763, .0589, [(-2.7314, .0589), (-2.6581, .0589), (-2.5681, .0589),
                             (-2.4355, .0404), (-2.324, -.0052), (-2.2159, .0043),
                             (-2.0847, .0044), (-1.9614, .0046), (-1.8389, .0047)], 9.648),
            (-2.886, .0446, [(-2.846, .0559), (-2.7623, .0735), (-2.6554, .069),
                             (-2.5132, .069), (-2.3874, .069), (-2.2782, .0156),
                             (-2.1505, .01), (-2.02, .01), (-1.8955, .01)], 3.49),
        ]:
            with self.subTest(y=y):
                score = check_deck(fixture(), trace(y=y, landing=z, hold=z, outbound=path))
                self.assertEqual(score["status"], "stock-relief")
                self.assertEqual(score["maxObservedErrorMm"], worst)

    def test_extended_stock_starts_cover_the_filmed_landing(self):
        # Recorded first-person sample positions from 231117-418, after
        # mounting. The rest of the round trip is simulated.
        path = [(-2.876, .0513), (-2.7929, .0713), (-2.6784, .0706), (-2.5368, .0706),
                (-2.4026, .0706), (-2.2814, .0163), (-2.1395, .01), (-2.002, .01)]
        log = trace(y=-2.9268, landing=.0293, hold=.0293, outbound=path)
        score = check_deck(fixture(), log)
        self.assertTrue(score["passed"], score)
        self.assertEqual(score["maxObservedErrorMm"], 4.332)
        self.assertEqual(score["transfers"][1]["errorMm"], -1.559)
        self.assertEqual(score["stationStart"]["stockMm"], 30.859)
        self.assertIn("profileExtension", score)
        # Checking the station must never suppress an earlier ship violation.
        ship = log.replace(f"cell={SHIP} x=0 y=0 z=0 zMin=0 zMax=0",
                           f"cell={SHIP} x=0 y=.1765 z=.0134 zMin=0 zMax=.0134", 1)
        failed = check_deck(fixture(), ship)
        self.assertEqual(failed["status"], "height-error")
        self.assertEqual(failed["violation"]["cell"], SHIP)
        self.assertEqual(len(failed["transfers"]), 4)
        self.assertFalse(failed["missing"])

    def test_crest_starts_cover_the_filmed_landing_and_hold(self):
        # Landing and first step from 141957-491. Use the normal synthetic
        # walk after that step to isolate the arrival checks.
        path = [(-2.7206, .0589), (-2.35, .0252), (-2.05, .010)]

        def score(y=-2.7376, landing=.0589, hold=.0589):
            return check_deck(fixture(), trace(y=y, landing=landing, hold=hold, outbound=path))

        result = score()
        self.assertTrue(result["passed"], result)
        self.assertEqual(len(result["transfers"]), 4)
        for sample in (result["transfers"][1], result["stationStart"]):
            self.assertEqual(sample["stockMm"], 58.942)
            self.assertEqual(sample["errorMm"], -.042)
        self.assertIn("profileExtension", result)
        self.assertNotIn("profileExtension", score(y=-2.747))
        self.assertTrue(score(y=-2.732)["passed"])
        self.assertEqual(score(y=-2.7319)["status"], "unverified")
        self.assertEqual(score(landing=.068942)["violation"]["errorMm"], 10)
        self.assertEqual(score(hold=.048942)["violation"]["errorMm"], -10)

    def test_stock_descent_only_from_the_surveyed_start(self):
        # Station motion from 141957-491. The other cells are simulated.
        path = [(-2.7206, .0589), (-2.6969, .0589), (-2.666, .0589), (-2.6287, .0589),
                (-2.5737, .0589), (-2.5123, .0503), (-2.4476, .0293), (-2.3861, .01),
                (-2.3193, .01), (-2.2535, .01), (-2.1885, .01), (-2.1235, .01),
                (-2.0577, .01), (-1.991, .01)]
        log = trace(y=-2.7376, landing=.0589, hold=.0589, outbound=path)
        score = check_deck(fixture(), log)
        self.assertTrue(score["passed"], score)
        self.assertEqual(score["descentProfile"], "20261231-150137-084-DenDeckProfile")
        self.assertEqual(score["motionSamples"], dict(crest=7, descent=6))
        self.assertEqual(score["maxObservedErrorMm"], .042)
        self.assertEqual(score["transfers"][1]["errorMm"], -.042)
        # Keep the same transfer. Move only the settled start by one log unit.
        for y in (-2.7377, -2.7375):
            with self.subTest(y=y):
                shifted = log.replace(f"cell={STATION} x=0 y=-2.7376", f"cell={STATION} x=0 y={y}")
                prior = check_deck(fixture(), shifted)
                self.assertNotIn("descentProfile", prior)
                self.assertEqual(prior["status"], "height-error")
                self.assertEqual(prior["violation"]["errorMm"], -16.84)
                self.assertEqual(prior["maxObservedErrorMm"], 16.91)

    def test_descent_limits_are_local_and_strict(self):
        def score(y, height_mm):
            path = [(-2.72, .0589), (y, height_mm / 1000), (-2.2, .01), (-2.05, .01)]
            return check_deck(fixture(), trace(y=-2.7376, landing=.0589, hold=.0589, outbound=path))

        for y, low, high in [(-2.4476, 26.357, 69.33), (-2.3861, 4.259, 65.32),
                             (-2.36328, -4.821, 61.979)]:
            for boundary, sign in ((low, -1), (high, 1)):
                with self.subTest(y=y, sign=sign):
                    self.assertTrue(score(y, boundary + sign * 9.999)["passed"])
                    violation = score(y, boundary + sign * 10)["violation"]
                    self.assertEqual(violation["expectedMm"], [low, high])
                    self.assertEqual(violation["errorMm"], sign * 10)

    def test_approach_is_bounded_and_preserves_the_old_join(self):
        def score(y, z):
            path = [(y, z), (-2.75, .0684), (-2.35, .0252), (-2.05, .010)]
            return check_deck(fixture(), trace(y=-2.9419, landing=.0224, hold=.0224, outbound=path))

        self.assertTrue(score(-2.91, .037)["passed"])
        self.assertEqual(score(-2.942, .0224)["status"], "unverified")
        for z in (.026391, .047020):
            with self.subTest(z=z):
                violation = score(-2.91, z)["violation"]
                self.assertEqual(violation["expectedMm"], [36.391, 37.02])
                self.assertEqual(abs(violation["errorMm"]), 10)
        self.assertEqual(score(-2.8871, .055)["violation"]["expectedMm"], [44.308, 44.308])
        self.assertEqual(check_deck(fixture(), trace(y=-2.942))["status"], "unverified")

    def test_profile_never_follows_station_into_room_or_ship(self):
        for origin, destination in ((SHIP, ROOM), (STATION, ROOM), (ROOM, SHIP)):
            line = f"from={origin} returned=true to={destination} z=0"
            log = trace().replace(line, line[:-1] + "0.010")
            self.assertEqual(check_deck(fixture(), log)["status"], "height-error")
        log = trace().replace("zMin=0 zMax=0", "zMin=-0.01 zMax=0")
        self.assertEqual(check_deck(fixture(), log)["status"], "height-error")

    def test_unprofiled_station_stays_strict(self):
        result = fixture()
        result["berth"]["station"]["ref"] = "00000099"
        flat = trace(landing=0, hold=0, peak=0, tail=0, clear=0, returned=0)
        self.assertEqual(check_deck(result, flat)["status"], "level")
        self.assertEqual(check_deck(result, trace())["status"], "height-error")

    def test_original_edges_require_the_corrected_floor_and_matching_plugin(self):
        result = fixture()
        hashes = result["hashes"]
        original = hashes["OSFDockedRoom.esm"]
        hashes["OSFDockedRoom.esm"] = "397761C3BE427357B4B0A12BA45199EDF584E37C36E104DE4514FB33AA01C746"
        self.assertEqual(check_deck(result, trace())["status"], "unverified")
        hashes["Floor.nif"] = "039A6661CE2FB9433E440F76D6254971428D1E73BB34D3FFA75C68154D80A59F"  # inset
        self.assertEqual(check_deck(result, trace())["status"], "unverified")
        hashes["Floor.nif"] = "CA04D81C773912CF4CB723308F802CEC95C026F2F0CB4E2C5432CA11679631F7"
        self.assertTrue(check_deck(result, trace())["passed"])
        self.assertEqual(check_deck(result, trace(landing=0))["status"], "height-error")
        hashes["OSFDockedRoom.esm"] = original
        self.assertEqual(check_deck(result, trace())["status"], "unverified")

    def test_require_live_control_and_matching_geometry(self):
        result = fixture()
        for data, key, bad in ((result, "runtime", "other"), (result["hashes"], "OSFDockedRoom.esm", "other"),
                               (result["kits"]["B"], "y", 39.5), (result["berth"]["station"], "yaw", 0),
                               (result["berth"], "partner", "00000001"),
                               (result["control"]["B"], "owner", "00000001"),
                               (result["control"]["B"], "cell", ROOM),
                               (result["stages"]["control-B"]["game"], "snapshotStale", True),
                               (result["stages"]["control-B"]["game"]["position"], "z", 2.06)):
            with self.subTest(key=key):
                saved, data[key] = data[key], bad
                self.assertEqual(check_deck(result, trace())["status"], "unverified")
                data[key] = saved

    def test_unknown_or_unlocated_evidence_cannot_pass(self):
        base = trace()
        for log in (trace(y=-2.95), trace(x=.02), base.replace(" x=0 y=-2.856", "", 1),
                    base.replace("row=2", "row=7"), base.replace("zMax=0.0684", "zMax=0.074"),
                    base.replace("target=1.55", "target=-1.55"), base.replace("z=0.0517", "z=nan"),
                    base.replace("z=0.0517", "z=bad"), base.rsplit("[Room] PositionPlayer", 1)[0]):
            with self.subTest(log=log):
                self.assertFalse(check_deck(fixture(), log)["passed"])

    def test_require_observations_on_cover_and_after_it(self):
        for path in ([(-2.75, .05), (-2.35, .02)], [(-2.74, .06), (-2.05, .01)],
                     [(-2.35, .02), (-2.05, .01)], [(-2.75, .05), (-2.8, .05)]):
            with self.subTest(path=path):
                self.assertEqual(check_deck(fixture(), trace(outbound=path))["status"], "unverified")

    def test_require_return_walk_evidence_even_with_no_later_row_to_reveal_a_gap(self):
        lines = trace().splitlines()
        for marker in ("y=-1.2 z=", "Walk end y=-1.2", "Walk begin y=1.65"):
            with self.subTest(marker=marker):
                log = "\n".join(line for line in lines if marker not in line)
                self.assertEqual(check_deck(fixture(), log)["status"], "unverified")

    def test_measurement_stops_before_requested_release(self):
        result = fixture()
        log = trace()
        result["floorLogLines"] = len(log.splitlines())
        self.assertTrue(check_deck(result, log + f"\n[Room] cell={SHIP} z=9")["passed"])
        self.assertFalse(check_deck(result, log.rsplit("\n", 1)[0])["passed"])
