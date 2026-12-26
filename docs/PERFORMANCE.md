# OSF Seamless Spaceships performance baseline

## Optimization follow-up · 26 December 2026

The rerun paused after seven complete captures. The original eleven baseline records below remain unchanged. These comparisons use 57deeef and 29c32f0 with matching ladder models, settings and 1920 × 1049 client bounds. Both fresh baseline profiles and all five optimized captures are in the [archive](performance/).

Route | Before | After | Change in mean plugin update time
---|---:|---:|---:
Dock | [17.28 µs](performance/20261226-145342-865-Ship-Dock-Profile.json) | [6.45 µs](performance/20261226-150217-458-Ship-Dock-Profile.json) | −62.7%
Walk-in bay | [21.63 µs](performance/20261226-145751-578-Ship-Bay-Profile.json) | [12.79 µs](performance/20261226-150826-120-Ship-Bay-Profile.json) | −40.9%

These private measurements include setup between windows. The idle save check fell from 12.34–12.80 µs to 0.08–0.10 µs. The optimized traces recorded 19,725 early returns with automatic saves disabled. Bay update p95 barely changed, from 36.6 to 36.5 µs. The open bay still slowed game-thread updates. On the profiled exit, sleeps took 14.76 ms, processing loads took 0.39 ms and readiness checks took 0.015 ms. Returning from The Eye averaged 26.34 ms inside the original call and nested hooks, including 10.53 ms switching interiors. The dock eligibility check averaged 0.021 ms on returns.

Normal DLL route | Median movement total in ms, before → after | Median peak gap in ms, before → after
---|---|---
[Hatch](performance/20261226-151656-477-Ship-Hatch-Release.json), four trips | Board 14.18 → 16.95, exit 22.60 → 20.72 | Board 18.85 → 24.02, exit 33.86 → 32.74
[Dock](performance/20261226-151418-688-Ship-Dock-Release.json), three trips | Station 12.52 → 10.93, return 25.63 → 28.66 | Station 16.72 → 15.52, return 29.33 → 32.81
[Bay](performance/20261226-151122-811-Ship-Bay-Release.json), one trip | Board 22.84 → 25.42, exit 38.47 → 28.92 | Board 37.56 → 42.91, exit 59.48 → 43.42

All 24 optimized transfers completed without a logged loading menu or fade. No optimized window exceeded 50 ms. The direct hatch boarding peak increased 27.4%, crossing the comparison warning threshold. The normal DLL results are mixed and do not establish a transfer or FPS improvement. Reverse-order repeats, a new control and the ladder comparison were incomplete. The ladder run lost foreground before sending input. Live saves with the new code remain unverified. Do not count interrupted captures as passes.

## Original baseline

26 December 2026 · Starfield 1.16.244.0 · 11 complete captures · 85,358 game-thread intervals · 46 modded transfers and 16 control transfers

**The slowest transfer was a 38.47 ms walk-in bay exit.** Returning to the docked ship averaged 25.83 ms, more than twice the cost of going to the station. The most severe individual hitch was a 135 ms settling interval on the earlier build. It did not reproduce. The strongest steady-state signal was slower updates while the walk-in bay was held open.

The plugin reported no load menu or fade during any of the 46 timed transfers. Ten captures met the performance limits. The [archive](performance/) retains the failed capture as well. Rescoring all eleven from the raw data reproduced the saved measurements exactly. Temporary test profiles were removed. See [how to run the benchmark and browse the history](BENCHMARK.md).

## Direct hatch with and without the mod

The current normal DLL reduced the median peak gap from **909.33 to 18.85 ms** boarding and **826.96 to 33.86 ms** exiting. Each peak is the longest interval between game-thread callbacks during an action and its four-second recovery. Results include missed callbacks, menu loads and other engine work. They do not measure displayed FPS or time until input returns.

The first two numeric columns are medians of four peaks. The next three are p95 intervals from steady windows. All times are milliseconds. CPU is process CPU time divided by elapsed time. Memory is process private MiB at the end of each window.

Capture and build | Board | Exit | Far p95 | Near p95 | Inside p95 | Near CPU cores | Near MiB | Near minus far MiB
---|---:|---:|---:|---:|---:|---:|---:|---:
[Hatch Control](performance/20261226-125418-604-Ship-Hatch-Control.json) · 50476f6 | 911.52 | 828.01 | 12.45 | 13.85 | 13.65 | 7.87 | 13730.4 | 33.3
[Hatch Release](performance/20261226-135534-964-Ship-Hatch-Release.json) · 50476f6 | 20.77 | 37.65 | 11.81 | 14.62 | 13.60 | 7.20 | 13898.7 | 252.6
[Hatch Release](performance/20261226-140850-060-Ship-Hatch-Release.json) · 50476f6 repeat | 17.99 | 31.43 | 12.17 | 14.82 | 13.97 | 6.96 | 13975.3 | 326.6
[Hatch Control](performance/20261226-143722-248-Ship-Hatch-Control.json) · 57deeef | 909.33 | 826.96 | 11.85 | 13.21 | 13.80 | 7.72 | 13540.7 | 48.4
[Hatch Release](performance/20261226-143225-782-Ship-Hatch-Release.json) · 57deeef | 18.85 | 33.86 | 11.78 | 14.89 | 13.75 | 7.06 | 14005.7 | 204.7

**Preloading may have a steady cost.** At the same hatch, the current release had a 1.68 ms higher p95 interval than its control. The earlier pair differed by 0.77 ms. Private memory grew 205–327 MiB between the far and near windows with the mod, versus 33–48 MiB in controls. The current release used 465 MiB more private memory than its control near the ship, but the difference was already 309 MiB at the distant marker. The difference in growth was about 156 MiB. Process CPU use near the ship was lower with the mod. Check streaming and GPU residency over many approach and unload cycles before interpreting this as a leak or changing preloading.

Far from the ship and inside it, current p95 intervals were within 0.1 ms of the matched control. The release had one 55.05 ms idle interval. Short windows cannot isolate background load.

## Crossing costs

Each pair is **board / exit**, or **enter station / return home** for Dock. All values are ms. Total covers the plugin's timed PositionPlayer region, including engine work. Move is the nested movement region. Settling is the worst interval over the following ten updates. Window peak is the external sampler's worst gap across all action windows in that direction. Ladder times measure the cell transfer during a climb. The player spent several seconds on the ladder.

Capture and build | Trips | Mean total | Mean move | Worst settling | Window peak
---|---:|---:|---:|---:|---:
[Bay Profile](performance/20261226-125750-453-Ship-Bay-Profile.json) · 50476f6 | 1 | 20.88 / 24.04 | 15.73 / 17.92 | 28.05 / 17.86 | 33.46 / 36.91
[Dock Profile](performance/20261226-130041-043-Ship-Dock-Profile.json) · 50476f6 | 3 | 12.02 / 27.02 | 5.40 / 13.45 | 12.04 / 24.51 | 18.03 / 33.61
[Hatch Release](performance/20261226-135534-964-Ship-Hatch-Release.json) · 50476f6 | 4 | 15.54 / 24.05 | 10.31 / 17.32 | 19.92 / 135.02 | 23.67 / 134.99
[Ladder Profile](performance/20261226-135947-175-Ship-Ladder-Profile.json) · 57deeef | 2 | 13.72 / 18.25 | 9.13 / 12.59 | 21.48 / 14.33 | 24.16 / 29.07
[Hatch Release](performance/20261226-140850-060-Ship-Hatch-Release.json) · 50476f6 repeat | 4 | 13.36 / 19.71 | 8.45 / 13.63 | 21.36 / 22.74 | 24.33 / 32.65
[Dock Release](performance/20261226-141208-373-Ship-Dock-Release.json) · 57deeef | 3 | 12.33 / 25.83 | 5.28 / 13.01 | 13.57 / 24.61 | 18.20 / 30.27
[Bay Release](performance/20261226-142236-369-Ship-Bay-Release.json) · 57deeef (2560 × 1409) | 1 | 20.36 / 25.82 | 14.98 / 19.19 | 20.81 / 18.69 | 32.77 / 38.62
[Hatch Release](performance/20261226-143225-782-Ship-Hatch-Release.json) · 57deeef | 4 | 14.49 / 22.82 | 9.45 / 16.59 | 20.37 / 22.04 | 24.65 / 37.17
[Bay Release](performance/20261226-144616-321-Ship-Bay-Release.json) · 57deeef | 1 | 22.84 / 38.47 | 17.39 / 28.81 | 22.62 / 27.09 | 37.56 / 59.48

**Returning to the ship from The Eye is consistently slower.** All three current returns took longer than all three station entries. The means differ by 13.50 ms. About 7.74 ms of that difference is in [interior movement](../src/ShipTransitionController.cpp#L1478), which includes the engine call and arrival setup. The remaining 5.76 ms lies elsewhere in [HandlePositionPlayer](../src/ShipTransitionController.cpp#L1935)'s timed region. The older profile shows the same direction, 27.02 vs 12.02 ms. Neither component is pure mod CPU time.

**Going back outside has an explicit streaming cost.** At 1920 × 1049 the current bay exit spent 28.81 of 38.47 ms in exterior movement, including a 17 ms destination wait. The 59.48 ms peak in that action window exceeded the 50 ms review threshold. The longest settling interval was 27.09 ms. The separate 2560 × 1409 run spent 19.19 of 25.82 ms in exterior movement and reported an 11 ms wait. With one crossing each, this difference cannot be attributed to display size. The current direct hatch run averaged 6.50 ms and the earlier runs averaged 6.75 and 3.50 ms of reported waiting per exit. These times are nested. Adding them to the total would double-count them.

**Holding the bay open warrants a rendering trace.** At 1920 × 1049, p95 intervals rose from 11.88 ms near the closed bay to 14.60 ms while held open. At 2560 × 1409 they rose from 12.07 to 14.97 ms. In the older profile they rose from 11.64 to 14.24 ms. The per-update door logic below is too small to explain a change of that size by itself. Check GPU time, draw calls and streamed geometry with matched camera poses before attempting to skip work.

### One failed performance check

In the [first complete release run](performance/20261226-135534-964-Ship-Hatch-Release.json), transition 2 took 22.68 ms. It included 15.62 ms in the exterior move and a reported 6 ms of waiting within that path. The plugin then measured **135.02 ms** between settling updates. The independent queue sampler saw **134.99 ms** in the same exit window. The next three exits peaked at 34.84–39.95 ms across their whole windows.

That process also had five gaps above 50 ms while idle, the worst at 147.06 ms. Three more gaps of 74–79 ms occurred about four seconds into the first exit window. In the [repeat on the same DLL](performance/20261226-140850-060-Ship-Hatch-Release.json), all eight transfers completed with no gaps over 50 ms. Its worst exit gap was 32.65 ms and worst settling interval was 22.74 ms. Cause remains open. Neither the engine nor the mod can be singled out from these traces.

## Where update time went

These private builds time the production functions. Counts include setup and travel between the first and last windows. Each row is one process. Timers are inclusive and add some overhead. The empty timer had a median of 0 µs and p95 of 0.1 µs. It measures clock granularity, excluding the cost of writing a record.

Route and build | Updates | Mean µs | Median µs | p95 µs | p99 µs | Max ms
---|---:|---:|---:|---:|---:|---:
Walk-in bay, 50476f6 | 9,922 | 20.33 | 16.9 | 34.1 | 50.0 | 2.360
Dock, 50476f6 | 9,945 | 14.98 | 14.6 | 25.3 | 39.5 | 0.590
Ladder, 57deeef | 12,159 | 24.11 | 18.4 | 41.2 | 61.5 | 2.548

- **Polling while no save is due** consumed most of the regular update on the pad. Next to the closed ladder hatch, [ServiceDeferredTravelAutosave](../src/ShipTransitionController.cpp#L1059) took 12.44 µs of 18.25 µs per update. On the docked ship it took 11.13 µs of 14.74 µs. In that window the nested menu check took 10.91 µs. The harness disabled automatic saves. This measures polling only.
- **Active ladder work** averaged 24.1–28.6 µs per update in the four crossing windows. [ClearTheWay](../src/LadderHatch.cpp#L404) averaged 4.60 µs over 4,243 calls, with a 1.38 ms maximum. The most expensive hatch update, 2.54 ms, occurred on the final walk away. The six bay clearance calls peaked at 0.223 ms. Menu checks can run inside multiple services, so the timings overlap.
- **Scene management** averaged 2.15–3.08 µs per update across the three runs. The landed entrance scans were infrequent, four calls at 0.51–0.59 ms. Seven docked scans peaked at 3 µs. Managed scene disposal took around 2 ms per logged detach in these profiles. The current normal DLL reached 4.24 ms on a walk away from the bay. The synchronous mount request was only hundredths of a millisecond. Asynchronous loading continues after it returns.
- **Walk-in bay monitoring** rose from 0.41 µs per update near the closed bay to 7.56 µs while held open. The full update averaged 24.29 µs while open. One approach update reached 2.34 ms, and the arrival service peaked at 2.21 ms.

These update costs are small next to multi-millisecond engine movement and settling. They exclude other hooks, rendering and asynchronous work.

## Recommended order of work

1. **Investigate the exit hitch first.** Correlate the original move, the exterior finalizer, the next ten updates, streaming completion, OS scheduling and GPU presentation on a repeated affected run. Include the same idle control. The long interval came after the timed move, so optimizing the move alone may leave it unchanged.
2. **Separate the recurring transfer costs.** Time the original engine call, destination preparation and post-move cleanup separately in the private build. On ship returns, look for duplicate ship or door resolution within one transition. On exterior exits, split [FinishLoadingOutside](../src/ArrivalWaits.cpp#L46) into completed-load processing, readiness checks and sleep time. Only reuse results that are still valid in the same phase. Keep every readiness condition, timeout, fallback, pathing check and update order.
3. **Skip unnecessary polling when no autosave is pending.** Test a synchronized pending check before reading player, hatch and UI state. Release the lock for engine calls and recheck the request before mutating it. Verify concurrent arming, deferred flush timing, menu changes, death, save/load and teardown with autosaves enabled. The opportunity is roughly a dozen microseconds per quiet update. That is too small to explain a 135 ms stall.
4. **Leave collision, scan cadence and preload distances alone for now.** If repeated traces show a problem, look for redundant operations on unchanged geometry within one update. Preserve the existing invalidation when a model reloads, a lid changes, the player crosses or a cell disappears. Never keep borrowed nodes across updates. Compare both directions, walk-away cleanup and memory before accepting any change.

No optimization was applied. The benchmark targets are private and the extra timing scopes compile out of the normal DLL.

## Scope and reproducibility

The local test harness ran Starfield 1.16.244.0 on a Ryzen 9 7950X with an RTX 3080 installed, driver 32.0.16.2147. The client measured 1920 × 1049 at startup and cleanup except where a different size is marked. Keep the larger bay capture separate. Preferences allowed dynamic resolution, with VSync and frame generation off. Each process used the same disposable save and ten-second steady windows. Automatic game saves were off. No other gameplay mods were part of the test profile.

There are two builds because ladder climbing arrived in the checkout during the experiment. Use the full hashes and settings in the linked JSON records as the identity of each measurement.

- **50476f6** was built before the ladder change and history rewrite. The release DLL hash starts with 14BDA951 and matched the installed binary at benchmark time. The tests used a copy of the shipped config. The first control and first completed release used the same scenario script. The repeat used the newer script, which added a separate ladder branch without changing the direct hatch steps.
- **57deeef** contains the ladder feature and ten required model files. Its release DLL starts with B129D4AD and the private profile DLL with 5C284E64. These builds ran only in test profiles. The direct Hatch route disables climbing in the test copy to preserve the original activation sequence. The Ladder route uses defaults. The routes exercise different behavior.
- **Control** omits the mod. **Release** runs the normal releasedbg DLL. **Profile** times instrumented production functions. Every mode uses the same sampling method, with the matching observer for its build. The scenarios visit New Atlantis and The Eye with ship 000F31C7 or, for the walk-in bay, 000F2C63. The walk-in test positions the player across the seam by console. Only the ladder test used movement keys. The receipts confirm 18 W holds and 20 S holds, each released in the verified game session.

Three captures were excluded. The 12:46:36 UTC pilot sampled worker invocations several times per game update. At 12:52:25 UTC the owned process exited on the first approach before boarding. The cause is unknown. The 14:27:12 UTC control opened at 2560 × 1409 and ended at 1920 × 1057. We excluded it and repeated the control with matching client bounds. Temporary profile cleanup was confirmed for all three.

These short runs do not measure GPU time, input latency, long-term leaks, a full mod list, physical walking through the horizontal bay, actual save writes or large custom ships. Keep the raw logs and traces locally under artifacts/game-tests. The [runbook](BENCHMARK.md) covers rebuilding, rescoring and comparing the [tracked snapshots](performance/).
