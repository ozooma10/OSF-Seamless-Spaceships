# Ship performance workbench

Run from the project in PowerShell 7. The [recorded results](PERFORMANCE.md) identify the measured builds and any incomplete runs. Use the saved JSON distributions in [performance](performance/) for comparisons. Each file is a complete capture, including runs that exceeded a performance threshold.

## Build and check offline

~~~powershell
.\tools\Test-ShipPerformance.ps1
xmake test -v
python tools/audit-hygiene.py
python -m unittest discover -s tools/profiling -v
~~~

With no options the runner stages the releasedbg plugin under build/benchmark-stage. It also builds two private targets and writes build/windows/x64/releasedbg/benchmark.json. The observer samples the game thread and identifies the generated ship and both doors during setup. ShipProfile times the production code with additional counters. The normal DLL keeps its existing transition logs and compiles out the profiling scopes. Rebuild after changing the plugin, dependencies or assets. SkipBuild checks the files against the manifest. It measures that pinned build, which can predate the working tree.

## Collect one live capture

Run only for requested benchmarks. Check the test harness cloud runners first. A worker needs the correct Starfield build, harness fixture, Auto Load and Address Library. For the local watcher with a prepared OSF Testing profile, after the offline build, use one queue submission per case. Run serially and leave CPU and GPU load stable.

~~~powershell
$harness = '..\OSF Test Harness'
& "$harness\Submit-CloudTest.ps1" -Runners
& "$harness\Submit-GameRun.ps1" -List
$payload = @(Get-Item 'build\windows\x64\releasedbg\*.dll','build\windows\x64\releasedbg\benchmark.json' | Select-Object -ExpandProperty FullName)
$payload += @(Get-ChildItem assets -Recurse -File | Select-Object -ExpandProperty FullName)
$case = @('-SkipBuild','-Mode','Release','-Route','Hatch','-Rounds','4')
& "$harness\Submit-GameRun.ps1" -Script 'OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1' -ScriptArgs $case -Payload $payload -Purpose 'Measure repeated ship transfers on the New Atlantis pad' -Wait
~~~

Use Control for a mod-absent reference on Hatch, Release for the normal DLL and Profile for the instrumented DLL. All three load the observer and harness. The private profile copies the source profile's game settings, disables game autosaves and loads only the test payload, Auto Load and Address Library. The harness checks a single disposable save and a new process handshake. The runner checks loaded module hashes and staged models. The observer and profiler use bounded, process-specific memory mappings read by the runner after shutdown. The session log, input receipts, profile cleanup record, per-window markers and binary traces stay in artifacts/game-tests under the UTC run ID.

Route | Rounds used | Workload
---|---:|---
Hatch | 4 | Nova Galactic hatch. Direct activation both ways. On ladder-capable builds the test copy sets bLadderHatchClimb to 0 for this route only.
Bay | 1 | Taiyo walk-in bay. Hold it open, step across the plane using console positioning, observe the interior, return and walk away. This measures crossing work without testing physical collision or walking speed.
Dock | 3 | Dock the generated home ship with The Eye. Visit the station through the airlock and return through its partner.
Ladder | 2 | Requires explicit input authorization and -Interactive. Verify gameplay ownership and foreground before each bounded W or S hold. Check climb and dismount logs, destination cells and closure.

-ShipList takes another ship list with the same kind of door. For the walk-in bay in the trailer use -ShipList 00055FBC.

The route starts with five seconds of settling after the harness is ready. Steady windows last ten seconds by default. The harness visits pad marker 00023604 and uses BEDebug quest 002C0FD8 to instantiate a home ship from 00055FC0 or 00055FBF. Generated reference IDs vary. Compare the selected ship base and door type. Landed runs sample a distant position, approach twice with an unload between, and allow eight seconds after repositioning before the first door activation. Action windows include command dispatch, state observation and four seconds of recovery. The longest gap in a window can come from unrelated work. A successful queue job confirms capture only.

## Score, archive and compare

~~~powershell
$run = Get-ChildItem artifacts/game-tests -Directory -Filter '*-Ship-Hatch-Release' | Sort-Object Name | Select-Object -Last 1
$out = "artifacts/metrics/$($run.Name)-$(Get-Date -Format yyyyMMddHHmmssfff)"
python tools/profiling/score.py $run.FullName --out $out --save-baseline docs/performance
~~~

Inspect report.md and metrics.json in the new output directory. For later captures, choose the intended reference before archiving the new result. For example, after a fresh Hatch release run use the previously archived Hatch release as follows.

~~~powershell
$reference = Get-ChildItem docs/performance -Filter '*-Ship-Hatch-Release.json' | Sort-Object Name | Select-Object -Last 1
$run = Get-ChildItem artifacts/game-tests -Directory -Filter '*-Ship-Hatch-Release' | Sort-Object Name | Select-Object -Last 1
$out = "artifacts/metrics/$($run.Name)-$(Get-Date -Format yyyyMMddHHmmssfff)"
if ($reference.BaseName -eq $run.Name) { throw 'Choose an earlier reference.' }
python tools/profiling/score.py $run.FullName --out "$out-comparison" --baseline $reference.FullName
~~~

The archive writer refuses to overwrite a previous record. A blocked capture cannot enter the archive. Store only reviewed metrics, never the generated game files or saves. Keep raw captures locally for rescoring. For an archived build, -PinnedBuild with -SkipBuild accepts a directory with the manifest, the three DLLs and their matching assets subdirectory. Do not compare different sampler generations, routes, hardware, drivers, INIs, assets, saves, scenario scripts, ship types or run lengths as if the build were the sole variable.

## Browse the history

Generate the standalone report from the tracked measurements on any machine with Python 3. No game installation or raw traces are required.

~~~powershell
$page = "artifacts/metrics/ships-$(Get-Date -Format yyyyMMddHHmmssfff).html"
python tools/profiling/history.py docs/performance --out $page
~~~

Open the page locally and expand a run to inspect the transfer, steady-state and profiling tables. The bars show the median of the maximum game-thread gaps per crossing window in each direction. They saturate at 50 ms. Numbers retain the full scale. When two snapshots meet the scorer's comparison rules, the later run includes changes against the earliest matching record. Use --baseline with score.py to select a different reference. Check the stored sampler and runner hashes if the measurement code changes. Bump the schema for a changed sampling method.

### Inspect transition phases

Profile runs from 29c32f0 onward include a phase table. It sums time for each scope in each action window using the mean in µs multiplied by the call count and divided by 1,000. Look at the counts in the JSON when a scope can run more than once. A missing timer produces a dash. Earlier builds lack these timers.

Scope | What it measures
---|---
position_hook | Entire PositionPlayer handler, including the original call and work after the logged transition total ends
position_engine | Original call and any nested hooks, including this mod's move and loading hooks
switch_interior | Interior cell switch including the existing synchronous ship loading guard
finalize | Conditional loading-screen finalization after the original call
docked_probe | Live checks for a docked door or cockpit request
exit_ready | Exterior readiness evaluations, including the attached grid
attach_loads | Processing completed loads between readiness evaluations
exit_sleep | Actual elapsed time in requested sleeps, including scheduler delay. Each asks for half a millisecond and takes about one. Older captures asked for one and took about two.
game_wait | The original game wait when the shortcut cannot be used
move_to_switch, move_to_paths, move_to_loads, move_to_camera, move_to_end | The move into an interior in order, each part from the end of the one before: up to the cell switch, the wait for path searches, the wait for loads, the camera update, and the end. move_to_paths includes switch_interior.
cell_queue | Attaching and detaching outdoor cells, in every update where it is not left out
pick | The game's own check of what the crosshair is on
distant_pick | Looking for the landing ramp from further away: one or two more of the game's checks, while the crosshair is on nothing near the player's landed ship
held_door | One update of the model of an opened bay door that is held in its open look, including the wait for its lock. Now and then another model is counted that shares its bit.
visual_boost | How long shadows and indirect light were raised after an arrival. A span to line up with the frame times, not a cost.

The autosave timer includes the initial lock and pending check. The zero-duration save_idle marker counts returns before engine queries. Other services can also call the menu check. A lower menu count does not by itself indicate missing coverage.

## Reading the numbers

- Intervals are elapsed time between coalesced game-thread queue callbacks. Missed callbacks can enlarge gaps. GPU rendering, presentation and the exact time controls return to a player are outside this measurement.
- CPU cores are the process CPU-time delta divided by elapsed time. Private and resident MiB are process totals at window end. They include engine, streaming, graphics and harness costs.
- A transition total spans the plugin's PositionPlayer timing region, including engine work. Move times are nested in that region. The settling measure is the longest interval measured by the plugin over the next ten updates, starting at the end of that region. A mount time measures the synchronous request only. Loading can continue afterwards.
- Profile durations are inclusive wall times in microseconds. The frame scope covers ShipTransitionController::OnFrame. It includes nested service timers and excludes worker posting, other hooks and work continuing asynchronously. The menu timer can also run for companions. Never add overlapping scopes. The empty timer records clock quantization, without subtracting any estimate from results. The allUs section includes the setup and travel between the first and last windows.
- The median averages the two middle samples for even counts. p95 and p99 use nearest rank. With few crossings the high percentiles are just maxima. In the JSON, clientPx is the game client area. The scorer checks the first valid status, intervening input receipts and cleanup for a size change. It cannot detect a resize and restoration between receipts. Display settings are preferences. Neither measures the internal rendering resolution.
- Scores use exit 0 for complete measurements within hard limits, 1 for an observed loading screen, fade or transition total or settling interval over 100 ms, and 2 for incomplete or incompatible evidence. The 50 ms review and 100 ms failure levels follow the earlier Seamless Transitions ship tests. Whole-window gaps above 50 ms are review flags, including control loads.
- Comparison warnings need both a relative and absolute increase. The screening levels are 10% and 0.5 ms for steady p95 intervals, 20% and 1 µs for mean update cost, 20% and 2 ms for median transfer, settling and peak gaps, and 5% and 128 MiB for private memory. These floors suppress small timing and memory fluctuations. They are investigation triggers, not statistical significance tests. Repeat in reversed order before attributing a change.
