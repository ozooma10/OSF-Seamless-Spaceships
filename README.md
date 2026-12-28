# OSF Seamless Spaceships

lets you board and leave ships without a loading screen.

## Building

You need Visual Studio 2022 with C++ and [xmake](https://xmake.io).

```powershell
git clone --recurse-submodules <this repository>
xmake f -m releasedbg -y
xmake build
xmake test -v
python tools/audit-hygiene.py
```

If `XSE_SF_MODS_PATH` points to your mods folder, the build copies the plugin and its models there.

## Comparing ship performance

`pwsh -File tools/Test-ShipPerformance.ps1 -Mode Build` builds the observer, the instrumented plugin and the normal development DLL in private staging. For each revision, copy the three DLLs and `benchmark.json` from `build/windows/x64/releasedbg` into a separate directory with its `assets` folder. Use the same observer, settings and models on both sides. Record their actual SHA-256 hashes in the two manifests. For the single-activation Ladder route, set `bLadderHatchAutoClimb=1` in both test INIs before hashing.

For the shipping comparison, replace the normal DLL in each private directory with the verified release DLL, update its hash in `hashes` and set `"target": "release"` in `benchmark.json`. Use `-Mode Release` with `-Route Hatch` (direct transfer with climbing disabled) or `-Route Bay` (walk-through). The shipping log records transfers and loading screens. Only the external observer measures recovery because the shipping DLL omits the debug settling and approach records.

With permission for live tests, submit `tools/Test-ShipPerformance.ps1` through the game queue with `-SkipBuild -PinnedBuild <directory>` and pin the files with `-Payload`. Use `-Mode Profile -Route Bay -Rounds 1` for the walk-through and `-Mode Profile -Route Ladder -Interactive` for climbing. Ladder requires permission for foreground input. Use identical rounds and durations for each pair.

Use `-Route Bay -Rounds 4` to compare the first boarding with three returns in the same session. Each trip opens the bay, holds outside, crosses both ways and walks away before the next approach. The shipping route requires the default ship list `00055FBF`. It checks the ship, door and placement before replaying the seam and heading measured with `Profile`. The scorer verifies the outside and inside cells and both completed transfers for each trip. Use `Profile` for other ships and to verify the hold, crossing and auto-close logs. Keep first crossings separate from repeat crossings when investigating a hitch.

Score the resulting captures in fresh directories. Inspect review flags even when the exit code is zero. Tick gaps measure game-thread queue cadence and can include missed callbacks. They do not measure displayed FPS.

```powershell
python tools/profiling/score.py <baseline-capture> --out artifacts/before
python tools/profiling/score.py <candidate-capture> --baseline artifacts/before/metrics.json --out artifacts/after
```

## Checking horizontal landing bays

Run `xmake test --output-on-failure` without the game. `TestBayDoorCallbacks` checks both ways the game opens a door. `TestBayHullSearch` limits each lookup to one visit per distinct exterior door, ship and persistent cell, including repeated misses. Only references within 15 m of the door need a base form lookup. `TestCrossingAtSeam` checks boarding and leaving a rotated ship with simulated plugin IDs.

For a live check, use a disposable save with Horizontal Bay Walk-Through enabled and a landed ship with the bay under test. Start outside the closed door. Activate it once, then repeat from inside.

- Matilija LB750 and CLB30 should transfer the player once without exposing the wall. Wait five seconds after each transfer to check for a delayed second move.
- Stroud Stability Pro, Stroud Premium Edition 134LSE A and both doors of Matilija RVB1000 and LVB1000 should stay open until you walk through. Check that you cross without a shove or a visible wall and that the door closes after you move away.

Check the development log for `UncutBayInteriorWall` on the first group and `Bay OPEN_HOLD` with `atSeam=true` on the second. Restore the disposable save between cases. The offline tests cannot verify the loaded plugins, collision or door animations.

## Checking the camera after takeoff

The `Takeoff` route uses the [OSF Test Harness game queue](../OSF%20Test%20Harness/GAME_QUEUE.md), its fixture save and a temporary MO2 profile. It takes keyboard focus. Run it only with permission for desktop input. Build `ShipObserver` with `xmake build -y ShipObserver`. Use a local directory containing the DLL and INI for both Max-Q and Soft Landing. Keep these files out of the mod package.

For each boarding method, submit `OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1` through `Submit-GameRun.ps1` with `-Route Takeoff -Interactive -SkipBuild -FlightPlugins <plugins directory> -Boarding <method>`. Pin the observer and both flight DLLs with `-Payload`.

1. Use `-Mode Control` to fly without Seamless Spaceships.
2. Use `-Mode Release -PackageRoot <unpacked mod directory>` for each Seamless Spaceships build to compare. Pin its DLL too.

| Method | Starting view | Boarding action |
| --- | --- | --- |
| `Cockpit` (default) | First person | Choose Cockpit at the Stroud bay. |
| `ThirdPerson` | Third person | Choose Cockpit at the same bay. Leave subsequent camera changes to the game and mods. |
| `Walk` | First person | Open the Stroud bay and walk through. |
| `Ladder` | First person | Open the Nova hatch and climb. The observer must see a ladder traversal. |

For Walk and Ladder the control uses the game's Board action at the same entrance. With Seamless Spaceships the runner can activate the open hatch again to begin climbing. After recording the player on foot inside, it moves them near the pilot seat in the same cell and activates the chair. Check the boarding pictures before comparing flights.

The runner takes off, waits for Max-Q to finish and holds Get Up. The check uses Max-Q's debug log to verify the player piloted the ship and left the seat in the same interior. On this fixture the controls use first person (0) in the pilot seat and in orbit. Getting up restores the initial on-foot view, including third person (20). The camera stack should be empty at all three points. This route does not fly a landing.

Compare the `in-orbit` and `on-foot` screenshots in `artifacts/game-tests` across runs. A correct state alone cannot prove the view looks right. Check the loaded DLL hashes and temporary cleanup in `result.json`. To repeat the camera checks on an existing capture, dot-source `tools/profiling/Takeoff.ps1` and run `Test-FlightViews <run directory>`. This reads `events.jsonl`, the screenshots and the saved Max-Q log without touching the game.

## License

GPL-3.0 with an exception for linking against the game and modding libraries. See [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).
