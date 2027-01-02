# Native airlock handoff for Stage 5

## Continue on another PC

Use the `dev` branches of [OSF Seamless Spaceships](https://github.com/ozooma10/OSF-Seamless-Spaceships/tree/dev) and [OSF RE](https://github.com/ozooma10/osf-re/tree/dev). The Stage 4 observer source is at `234b9d3`. The [engine evidence](https://github.com/ozooma10/osf-re/blob/722f8a72c5db0c50b8aefd634375077f8d3b3762/tools/ghidra/context_repo/modules/world.seamless_transitions_core.json) is at `722f8a7`. Read the [docked runbook](../../README.md#checking-a-docked-ship-and-station) and [observer](observer/RoomObserver.cpp).

The proof used Starfield Steam 1.16.244.0, Address Library v21 and recursive submodules CommonLibSF `f2d6ebb33` and commonlib-shared `42aa24353`. From a fresh mod checkout, rebuild the private payload with

```powershell
git submodule update --init --recursive
python -B tools/airlock-proof/transition_room.py --docked
xmake build -y RoomObserver
```

The docked ESM from the passing run had SHA-256 `430B452A49D7A30850DE3E7E1E926A67979531A00003B6DFE656440C1777142A`. DLLs, saves, logs and video are local to the test machine. Run IDs below identify observations on that PC.

For filming and scoring, the sibling folder `OSF Seamless` or `OSF Seamless Transitions` supplies `Film.ps1`, `flight.py` and `pictures.py` at [8ee7520](https://github.com/ozooma10/osf-seamless-transitions/tree/8ee7520). Install NumPy and Pillow for scoring. Live runs use the sibling [OSF Test Harness](https://github.com/ozooma10/testing-automation/tree/2555845) and its local queue, private fixture saves, Auto Load mod and built harness tools. Check that PC's setup before any requested live run. Keep this solo fixture out of normal profiles and saves.

## What worked

Returning from The Eye through the unowned chamber requested Narion instead of Alpha Centauri at `102641+35E → 97891`. The station exterior unloaded. Cleanup released the occupied marker at `64350+1AB` after the normal ship relink had succeeded. In the baseline this happened 209 ms after `PositionPlayer` returned, while both stock doors still pointed at each other.

Run `20261230-193118-753` preserved vessel placements, kept the galaxy attached during the chamber leg and supplied Alpha Centauri on the verified return to the Silent Runner. All 60 samples retained the dock and doors. Both exterior models stayed loaded and the two corridor views were correct. A deliberate `InstantUndock` released both links and the partner. Lighting continuity still failed. Suppressing the whole boarding call can leave only sky visible even with correct docking telemetry.

## Stage 5 baseline and live docking pair

The failed trial `20261230-193745-188` both removed `LeaveOrbit` and tried `RE::BSGalaxy::GetSystemFormID(partner->GetFormID())` on return. It logged no correction and lost the dock. That result does not isolate which change mattered.

The controlled baseline `20261230-203730-782` at `e27a46f` retained the orbit. The observer calls `BGSPlanet::GetCurrentBodyFormID()` and then `BSGalaxy::GetSystemFormID(body)` immediately before each native entry. It checks that the result names a star. Both lookups resolved Alpha Centauri, and the ship return corrected Narion. The fixture still used fixed partner, interior and exterior IDs.

Run `20261230-205950-719` tested `d9862a1` with scorer `e17d0cf`. Only the route setup selects the station. The observer requires a single pair of reciprocal stock doors connecting the home ship's interior to one owned by its current partner. Each unoccupied vessel's exterior parent comes from observing the opposite endpoint during stock boarding. The occupied vessel uses GalaxyCell. In the chamber the galaxy stays attached even though `space=false`. Compare both `mounted=` lines with the direct boarding controls before interpreting the walk.

Both runs passed four native transfers, kept both models and the dock and original links for 91/91 observations, and released the pair and links on request. The maximum deck error went from 0 to 1.8 mm after reboarding, within the 10 mm limit. No blank frames were detected in 774 and 756 frames respectively. All four changes still failed exposure continuity in both runs. This proves the live checks only for this pair.

The docked clips run from the walk into the open doorway until the far door opens. Preserve the recorder exit check. The first live-pair attempt `20261230-205126-020` stopped on an intermittent `OSFTestInput.exe` crash after writing the outbound clip. Windows reported `GraphicsCapture.dll_unloaded`. The identical repeat finished both clips.

## Second station in Wolf

The Eye remains the default. To repeat the Silent Runner test at The Den use the docked runbook with `-ScriptArgs '-Docked','-Film','-DockTarget','TheDen'`. Both stations use horizontal door base `00169FAB`. The Den's door faces the opposite direction, rotating the mounted passage by π. The observer DLL and docked ESM hashes matched the live-pair baseline. The camera, orbit retention, placement, lighting and recording settings were unchanged.

Run `20261230-220227-268` at `c0ebe80` found partner `002AB7CF`, interior `002AB8F0`, station door `0021400B` and exterior parent `00214664`. The two bodies (`002AB7CF`, `00290FC8`) both resolved to Wolf. The return corrected Narion to Wolf. All four native transfers succeeded. Both chamber visits retained orbit, and 106/106 observations kept the dock, reciprocal doors and both exterior models. The exterior poses matched direct boarding. The last docked sample came 24.457 s after returning to the ship. The requested undock then cleared the partner and both links.

**Deck height failed.** The Den arrival was +51.7 mm. Walking resumed at local y = −2.856 m, the peak reached +60.9 mm by −2.359 m and height settled at +10.0 mm by −2.238 m. Direct boarding measured +10.0 mm at a different position. All five Den arrivals were +45.1 to +58.9 mm. The Eye's maximum error over the whole walk was 1.8 mm. All four brightness changes still failed. No blanks were detected in 871 frames, but the 116.65 ms gap near the first transfer exceeded the 100 ms coverage limit. See `The-Den-comparison.md` in the run folder.

Two fixture details matter when repeating the test. In `20261230-212819-389` the near-zero return heading used scientific notation and the player walked away from the door. `c930c9b` prints the same heading in decimal. In `20261230-213742-743` both filmed walks finished with 100/100 samples docked and zero blanks in 812 frames. The +68.4 mm peak stopped the test before the final checkpoint and undock. `c0ebe80` measures the same pre-undock window and applies the unchanged 10 mm limit after the release check. Keep incomplete attempts separate. Two outbound recorder exits crashed and one attempt timed out during ship setup.

## The Den deck comparison

The stock station reproduces the rise. Use the [docked runbook](../../README.md#checking-a-docked-ship-and-station) with the following alternative queue arguments for a separate survey. Both passes board through the original doors and use the same world coordinates before and after mounting. Neither requests chamber travel, filming or deliberate undocking.

- `-ScriptArgs '-Docked','-DockTarget','TheDen','-DeckProfile'` measures 22 stationary positions per pass in the stock boarding view. The first attempt stopped because landing shifted Y by 2.7 mm. Run `20261230-223154-501` at `b3b8d03` compared actual positions and failed full coverage. Two landings were 4.5 and 7.3 mm apart. The other 20 pairs differed in height by at most 0.097 mm.
- Append `,'-WalkDeck'` for ten short first-person walks per pass with the private observer built at `2d38190`. Only this mode creates the per-process deck event. Each walk stops short of the transition door. Run `20261230-223950-370` matched 10/10 starts within 0.82 mm horizontally and 0.607 mm vertically. All 55 stock and 52 mounted station observations retained the dock, both links and both models.

Read `result.json` → `deckProfile` and the `[Dock] deckWalk=` lines in `RoomObserver.log`. Each path stores elapsed milliseconds and world X, Y, Z in metres, separated by commas, with a pipe between samples. Compare heights relative to the stock station door pivot (Z = 2 m). Use the recorded positions after settling. The stationary and moving passes use different views and movement histories. At Y 42.047 m the stationary survey reported about +12 mm. Both first-person setups reported +58.942 mm before walking. Only compare stock against mounted within the same test. Survey success measures coverage, independent of the native travel score.

The flat deck is +10 mm. The strongest candidate for the crest is the stock cable cover `00187490` (base `002A8EB3`) centered near Y 42.042 m. Two more stand close by, `0018748E` and `00187491`. Its collision top including the apparent convex margin is about +58.94 mm. Each walk first reached its recorded maximum inside the cover's bounds. In some traces the player held that height past the edge. Median peaks were +61.9 mm stock and +62.8 mm mounted, with substantial repeat variation. The probe measures player position. Direct contact IDs remain unverified. See `Deck-comparison.md` and `Deck-comparison.html` in the walking run folder for traces and limits.

## Scoring deck height

The private docked runner freezes the log before deliberate undocking and checks height after testing release. It needs Python 3 on PATH. Both the runner and the offline film scorer use [deck_height.py](deck_height.py). To inspect height without changing the saved results or processing the video, run

```powershell
python -B tools/airlock-proof/deck_height.py 'artifacts/game-tests/<run>-DockedTransitionRoom'
```

`floorRange` retains the raw minimum and maximum in metres. Read `floorCheck` in `result.json` or `visibility.json` for millimetres, the four transfers, the first station observation, the largest observed error and any missing evidence. A pass requires **less than 10 mm** error in either direction.

- `level` uses the original zero datum on the ship, in the chamber and at stations without a matching survey. Fixed interior tests keep their original eight-transfer check.
- `stock-relief` requires The Den's surveyed door, passage placement, runtime, ESM and direct boarding control. The transfer and stationary samples each use the first-person stock starts at their own local Y, interpolated only from −2941.9 to −2732.0 mm and within 2 mm of the centerline. For this passage, local Y in metres is 39.3 minus world Y.
- During the first walk off the cover, interpolate each overlapping stock walk at the observed Y. Measure error from the closest edge of that range, with zero error inside. The original traces stay at +10 mm after settling. When the last stationary Y is −2737.6 mm, include the 16 additional stock descents only between their own measured endpoints. `descentProfile` identifies that survey. Require observations on the crest, descent and flat deck. From Y = −2055.2 mm onward and throughout the walk back, use only the +10 mm deck. Mounted measurements never set the limits.
- `height-error` records the first violation, its expected range, signed error and log line. It identifies a discrepancy against stock. It cannot establish the cause on its own. `unverified` blocks a pass when comparisons are missing or unreliable. The read-only command exits 0 for a pass, 1 for a height error and 2 for unverified evidence.

Rebuild the private observer before the next requested run. It logs XY at `PositionPlayer` return and numbers the station observations so gaps and unlocated extrema are detectable. A repeated `zMax` alone cannot locate a bump.

Offline checks used the recorded station samples inside simulated round trips. All eight comparable stock and eight mounted paths from `20261230-223950-370` fit the profile at observer precision. The largest mounted error was 9.648 mm. Two starts per pass at local Y = −3200 mm were outside the arrival survey. The Eye replay `20261230-205950-719` stayed at 1.8 mm. The earlier Den films `20261230-213742-743` and `20261230-220227-268` lack transfer XY and complete sample positions, so their deck results remain unverified under this check.

### First filmed run with stock height checks

Run `20261230-231117-418` at `b70b801` failed on the **outbound Silent Runner approach**. At local Y = +0.1765 m the ship reading was +13.4 mm, dropping to +7.8 mm 27 ms later. The previous ship approach stayed at zero. Log line 220 falls 7.700 s before the first transfer and inside a 383.25 ms recording gap.

The player crossed 70.9 mm less far into the doorway than in `20261230-220227-268`. The Den arrival shifted by the same amount to local Y = −2.9268 m, 39.7 mm beyond the original survey. Both scorers retained the ship failure and stopped height scoring at the +29.3 mm landing. The log independently shows a +71.3 mm walking peak at Y = −2.7929 m, 4.332 mm above the interpolated stock range, then +10 mm on the flat deck.

All four transfers completed. Both entries resolved Wolf and retained orbit. The return corrected Narion to Wolf. All 104 observations retained the dock, stock links and both models, followed by a successful intentional release. No blanks were detected in 846 frames. All four exposure checks failed and the first transfer had a 166.63 ms gap. See `Den-deck-comparison.md` and both MP4s in the run folder.

### Silent Runner doorway survey

Use the docked recipe with `-ScriptArgs '-Docked','-DockTarget','TheDen','-DeckProfile','-WalkDeck','-ShipDeck'`. Run `20261231-035011-104-ShipDeckProfile` at `cbe1d51` measured five first-person approaches and eleven settled drops per pass. Both used the original approach height at world Z = −0.926900 m. Restore that start before mounting. The original boarding door pivot is about 89 mm lower. The mounted test door opens once and stays open. The walks stop just past local Y +0.4 m, without preloading the station or requesting a chamber transfer.

All 16 pairs matched within 0.05 mm horizontally. Before the sill, both sets of drops settled at −5.273 mm. At local Y +0.1767 m, two drops per pass measured −5.273 mm stock and +0.002 mm mounted. The +5.275 mm difference begins near the leading edge of the added deck. Compare drops with drops and walks with walks.

All five stock walks stayed level. Mounted peaks were +11.809, 0, +13.376, +5.772 and +4.453 mm. The four rises peaked at Y +0.104 to +0.116 m, earlier than the filmed sample. The mounted passage can reproduce an over-limit rise without a transfer. The contacting shape remains unknown. Keep the strict ship check. The harness pass denotes survey coverage only. See `Deck-comparison.md`, `Deck-comparison.html` and `matched-deck.json` in the run folder.

### Isolating the Silent Runner floor edge

Run only with the private `-ShipDeck` survey above. Build one variant from the local Starfield Data folder, then add `'-ShipEdge','Inset'` or `'-ShipEdge','Extended'` to the queue arguments. Pin the variant ESM and NIF together with the same RoomObserver DLL. Omit `-ShipEdge` and use the original ESM for the ordinary survey. Keep generated game data local.

```powershell
# Set $env:STARFIELD_DATA to the installed game's Data folder.
$edge = 'Inset' # or 'Extended'
python -B tools/airlock-proof/ship_edge.py --data $env:STARFIELD_DATA --edge $edge
python -B -m unittest discover -s tools/airlock-proof
$bin = 'build\airlock-proof'
$variant = "$bin\ship-edge\$edge"
$payload = "$variant\OSFDockedRoom.esm","$variant\Meshes\OSFShipEdge\Floor.nif","$bin\RoomObserver.dll"
```

Reference `000830` alone points at the private static `000804`. Both variants have the same ESM. The builder checks the exact patch model and changes seven floats in its Havok box. They set the Y half extent, Y center, four near vertices and near plane. The top, far edge, radius and rendered geometry stay fixed. The baseline and both variants used the same observer DLL.

| Floor collision edge | Run | Walks with a rise | At least 10 mm | Maximum | Median local Y of positive peaks |
|---|---|---:|---:|---:|---:|
| Original at 0 | `20261231-035011-104` | 4/5 | 2/5 | +13.376 mm | +111.64 mm |
| Inset to +200 mm | `20261231-045106-171` | 3/5 | 0/5 | +8.016 mm | +94.52 mm |
| Extended to −250 mm | `20261231-045659-408` | 5/5 | 0/5 | +8.537 mm | −152.98 mm |

The inset at `9a018f6` left all eleven mounted drops unchanged to 0.001 mm. The extension at `54e0ef3` moved the median first peak 264.62 mm toward the ship. At Y −250.3 and −100.3 mm the mounted drops changed from −5.273 mm to −0.107 and +0.002 mm respectively. All stock walks stayed level. All three mounted configurations still settled 5.275 mm above stock at +176.7 mm. The two new surveys matched 16/16 positions each and retained the dock, both links and both models in 125/125 and 105/105 observations between ship checkpoints.

The exposed floor edge can produce a walking rise. Insetting it did not remove the original step. Neither variant justifies changing the ordinary fixture or the 10 mm limit. See `Deck-comparison.md` and `Deck-comparison.html` in the extended ship run for all three traces.

### Open doorway support with the ship floor inset

Use the same ship recipe with `$edge = 'BothInset'` for the build and `'-ShipEdge','BothInset'` in the queue arguments. Compare against `Inset`. Both use the identical 200 mm inset model on the ship. Only the four-byte base reference of the chamber floor changes. This is a diagnostic configuration for `-ShipDeck` only.

Run `20261231-052713-123-ShipDeckProfile` at `754b212` isolated the remaining support at the original threshold to the chamber floor `0008B0`. The threshold returned to stock height. The walking rise moved further inside and still reached +13.057 mm. Keep the ordinary geometry and strict 10 mm check unchanged. See `Deck-comparison.md`, `Deck-comparison.html` and `support-comparison.json` in the run folder. The engine evidence and limits are in OSF RE module `world.seamless_transitions_core` at `a73a02c`.

### Matching the two inset floors to the Silent Runner deck

Use the same private ship survey with `$edge = 'Matched'` and `'-ShipEdge','Matched'`. Run `20261231-132944-321-ShipDeckProfile` at `19d7cf2` used the same ESM, observer, save and two +200 mm insets as `BothInset`. The ship and chamber floors use the same model. Lowering the collision top by 5.2743 mm put both surfaces at local Z −5.2726 mm, the height measured in all eleven previous stock drops relative to the approach. The bottom, convex radius and visible mesh stayed fixed.

| Silent Runner measurement | BothInset | Matched |
|---|---:|---:|
| Mounted walks with a rise | 5/5 | 0/5 |
| Highest mounted sample above approach | 13.057 mm | 0.000 mm |
| Walks reaching the 10 mm limit | 1/5 | 0/5 |
| Largest settled difference from stock, rounded readings | 5.275 mm | 0.001 mm |

All 185 mounted walk samples stayed level, with at most 16 ms between samples. All 16 stock and mounted positions matched in XY. The eleven settled drops differed by at most 0.00024 mm before rounding. Docking, both links, orbit and both exterior models held for 123/123 observations between ship checkpoints. The open door stayed open. See `Deck-comparison.md`, `Deck-comparison.html` and `height-comparison.json` in the new run folder.

### Restoring both original edges at the corrected height

Use the same ship survey with `$edge = 'Flush'` and `'-ShipEdge','Flush'`. Run `20261231-135916-211-ShipDeckProfile` at `f2ed80c` restored both near faces from +200 mm to 0 mm. Compared with `Matched`, only seven Y values in the shared collision model changed. Both tops remained at local Z −5.2726 mm. The ESM, observer, save, visible geometry and 10 mm check stayed fixed.

All five mounted walks stayed level again, with 180 samples versus 185 previously and a maximum interval of 16 ms in both runs. The 16 positions matched exactly in XY. Across eleven drops the largest raw difference from stock remained 0.000238 mm (0.001 mm after rounding the individual heights). The first such reading moved from Y +249.7 mm to +99.7 mm. Docking, links, orbit and both models held for 104/104 observations, compared with 123/123 previously. See `Deck-comparison.md`, `Deck-comparison.html` and `edge-comparison.json` in the new run folder.

The insets were unnecessary for these Silent Runner approaches. Keep the calibration private.

### Extended Den arrival survey

Run separately with `-ScriptArgs '-Docked','-DockTarget','TheDen','-DeckProfile','-WalkDeck','-ExtendDen'` and `-TimeoutMinutes 10` on the queue. Run `20261231-035614-130-DenDeckProfile` at `c560fec` used the same observer and ESM as the ship survey. Each pass used the stock boarding doors and two sweeps of eight starts. All 16 pairs matched within 0.859 mm horizontally and 0.216 mm vertically. All 59 stock and 60 mounted station observations retained docking, links and both models.

Ten stock starts added nine distinct local Y positions at 0.1 mm precision. The new range extends 54.8 mm toward the chamber. Use these stock approaches only before −2887.1 mm. From that point onward the original starts and movement limits are unchanged. The film landed between −2929.7 mm (+29.104 mm) and −2924.8 mm (+32.070 mm). Replaying `20261230-231117-418` now gives +30.859 mm expected, +29.3 mm measured and −1.559 mm error at transfer and while stationary. All four transfers are covered. The largest Den error was +4.332 mm. The +13.4 mm ship failure remains.

The survey pass establishes coverage. In separate offline checks with the recorded station paths in simulated trips, all 14 stock paths starting on the cover fit. All mounted heights in the new approach strip were within 1.922 mm of stock. Over the full walk, six mounted paths fit and seven reversed by more than 2 mm, leaving them unverified. Mounted path 5 dipped to −11.363 mm at local Y −2299.41 mm, then recovered to +10 mm on the next sample. At observer precision it missed the original descent range by −16.949 mm. Investigate the descent and reversals separately before drawing conclusions about their cause. Keep the strict 10 mm limit. See `Deck-comparison.md`, `Deck-comparison.html`, `matched-deck.json`, `walk-replays.json` and `filmed-replay.json` in the extended survey folder.

### Filming the corrected floors at the original edges

Use only the isolated Silent Runner and The Den route. Build `Flush` as above. For this film the runner reads the observer DLL and its three matching source files from the variant folder. This keeps the filmed observer independent of the newer survey build. The comparison below used the saved observer from `20261230-231117-418` (SHA-256 `3B2E5233C0F82A24055A2FF220D028D7A5CC5B0E1B850BB372C73512347F2D08`). Use the matching build and sources from `b70b801` if recreating that control elsewhere. Keep payloads and captures local.

```powershell
$control = 'artifacts\game-tests\20261230-231117-418-DockedTransitionRoom'
$variant = 'build\airlock-proof\ship-edge\Flush'
$observer = 'RoomObserver.dll','RoomObserver.cpp','Dock.h','Orbit.h'
foreach ($name in $observer) { Copy-Item -LiteralPath "$control\$name" -Destination $variant }
$files = 'OSFDockedRoom.esm','Meshes\OSFShipEdge\Floor.nif' + $observer
$payload = foreach ($name in $files) { Join-Path $variant $name }
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\airlock-proof\Test-TransitionRoom.ps1' -ScriptArgs '-Docked','-Film','-DockTarget','TheDen','-ShipEdge','Flush' -Payload $payload -Purpose 'Film the corrected Silent Runner floors at The Den' -TimeoutMinutes 8 -Wait
```

Score the new folder with `score_transition_room.py` as in the docked runbook. For this ESM the Den profile requires the exact `Flush` mesh hash. The inset mesh uses the same ESM and is ineligible. The ship and chamber retain the strict 10 mm limit. Compare the previous film using its [extended Den replay](#extended-den-arrival-survey) and retain its original result.

Run `20261231-141957-491-DockedTransitionRoom` at `3e7106f` completed both films. The approach maximum fell from +13.4 mm to 0.0 mm. Both chamber visits and the ship return stayed at −5.3 mm. Four native transfers completed, both entries resolved Wolf and retained orbit, and the return corrected Narion to Wolf. All 54 observations retained docking, both links and both models until intentional undocking, compared with 104/104 previously.

The deck check stopped as **unverified**. The closure and landing both shifted +189.2 mm along the walk. The Den landing at local Y −2737.6 mm and Z +58.9 mm was 9.4 mm beyond the upper end of the surveyed starts. A separate comparison of moving samples at Y −2447.6 and −2386.1 mm found heights 16.840 and 16.910 mm below the stock range (log lines 193–194). No extrapolation was applied. Bracketing the landing and investigating the descent are separate experiments.

No blanks were detected in 812 frames. The largest transfer gap fell from 166.63 to 88.73 ms. All four exposure checks still failed. The source window changed from 5120×2880 to 1920×1080, with both films recorded at 640×360. Attempt `20261231-141416-344` stopped on an outbound recorder exit crash and is excluded. See `Compare-films.html`, `Den-deck-comparison.md`, `comparison.json`, `outbound.mp4` and `return.mp4` in the completed run folder.

### Extending the Den arrival range at the crest

Use the ordinary Den survey payload and `-ScriptArgs '-Docked','-DockTarget','TheDen','-DeckProfile','-WalkDeck','-ExtendDenCrest'` with `-TimeoutMinutes 10`. Keep `-ExtendDen` for the earlier approach extension. Run `20261231-144510-001-DenDeckProfile` at `50e0073` repeated the flat control, the previous endpoint and six new starts twice per pass. All 16 stock and mounted pairs matched in XY and reported height. Docking, both links and both models held for 69/69 stock and 63/63 mounted station observations.

Only the settled stock starts extend the arrival profile, from −2747.0 to −2732.0 mm at the upper end. The filmed arrival at Y −2737.6 mm falls between −2738.0 and −2737.0 mm. Both measured +58.942 mm. Replaying `20261231-141957-491` gives −0.042 mm error at the transfer and all four stationary readings. All four transfers now have height coverage. The first failure is on the later walk at log line 193, with a maximum absolute error of 16.910 mm at line 194. Leave the descent for a separate experiment.

The previous arrival range and all walking ranges were unchanged at 0.1 mm increments. Both saved clips reproduced the original visual and docking results. See `Deck-comparison.md`, `Deck-comparison.html`, `filmed-replay.json` and `filmed-visibility.json` in the new survey folder. The original film folder retains the initial unverified result.

### Walking down The Den from the filmed landing

Use the same Den survey payload with `-ScriptArgs '-Docked','-DockTarget','TheDen','-DeckProfile','-WalkDeck','-DenDescent'` and `-TimeoutMinutes 10`. Choose this instead of either range extension. Run `20261231-150137-084-DenDeckProfile` at `d96c322` repeated 16 first-person walks stock and then 16 mounted. All 32 settled starts matched the full world XYZ of `walk-A-arrival` in `20261231-141957-491` (46, 42.037628173828125, 2.058941602706909 m). Both passes used the original boarding doors and stopped short of the chamber. Docking, both links and both models held for 59/59 stock and 57/57 mounted station observations.

Every stock walk already had a measured sample outside the old 10 mm limit. Both flagged heights in the filmed run's observer log fall inside both new ranges. These are local millimetres with the new walks interpolated at the recorded film positions.

| Log line | Y | Filmed height | Old lower bound | Stock range | Mounted range |
| --- | ---: | ---: | ---: | ---: | ---: |
| 193 | −2447.6 | 29.30 | 46.14 | 26.357–36.694 | 24.345–31.194 |
| 194 | −2386.1 | 10.00 | 26.91 | 4.259–16.233 | 9.864–17.358 |

The −16.91 mm error came from comparing the flat deck at +10 mm with a lower bound interpolated across 143.4 mm of travel in stock walk 6 of `20261230-223950-370`. New stock walks 2 and 11 reached +10 mm earlier than the film. Walk 5 recorded it just 0.5 mm farther along. Across the 13 filmed motion samples the largest distance outside the new stock range was 0.054 mm. Across raw mounted samples on the strip it was 5.921 mm. The original walking range misses normal stock variation here. The unchanged scorer still reports `height-error`.

Check the raw paths too. Stock walk 7 and mounted walk 25 dipped 14.821 and 18.668 mm below the flat deck respectively between film positions. Both recovered on the next sample. Sampling intervals differed and the observer measures player position. Contact identity and the cause of those brief dips remain open. See `Deck-comparison.html`, `Deck-comparison.md` and `matched-deck.json` in the survey folder. Run `python -B descent-analysis.py` there to reproduce the comparison from the archived runs.

### Extending the stock descent and replaying the filmed round trip

The private scorer now includes 88 points from the stock half of `20261231-150137-084-DenDeckProfile`. Each segment runs from its last crest sample to its first settled deck sample. Selection uses the observed start at 0.1 mm precision. Across the walking strip at that precision, only the lower bound from −2587.3 to −2308.8 mm changed for this start. The upper bound, other starts, stationary and transfer checks and strict **less than 10 mm** limit are unchanged.

Offline replay of `20261231-141957-491-DockedTransitionRoom` now passes height as `stock-relief`. At lines 193 and 194, the lower bounds fell to +26.357 and +4.259 mm. Both measured heights are inside their ranges. The maximum error fell from 16.910 to 5.300 mm across the four transfers and walks. Station arrival still measured −0.042 mm error. The previous Den film `20261230-231117-418` still fails on the ship at 13.4 mm.

The original live result remains `blocked`. The full replay still fails the visual checks. Both clips reproduced the previous results across 812 frames, including the brightness changes at all four transfers. Docking, both links and both models held through 54 observations and the deliberate undock succeeded. See `descent-replay/filmed-replay.json`, `filmed-visibility.json` and `replay-inputs.json` under the descent survey folder. The original capture and earlier replays are intact.

## Isolating chamber entrance lighting

Keep the original chamber lights as the control. The private `-MatchChamberLights` experiment is limited to a filmed Silent Runner and Den round trip with `-ShipEdge Flush`. Build the [corrected floors and filmed observer](#filming-the-corrected-floors-at-the-original-edges) first. The extra ESM overrides only the three chamber light bases (local 0008B4–0008B6) from 002997EA (5k) to the endpoint light 000027BB (1k). The chamber CELL contents and all three light poses are identical. The three authored post-effect volumes use the same settings and image space 0007CCC9. This does not establish which settings the renderer actually applied.

For a requested repeat, pin the original files plus the override. The runner enables it only in the temporary test profile.

```powershell
python -B tools/airlock-proof/chamber_lights.py
$variant = 'build\airlock-proof\ship-edge\Flush'
$files = 'OSFDockedRoom.esm','Meshes\OSFShipEdge\Floor.nif','OSFChamberLights.esm','RoomObserver.dll','RoomObserver.cpp','Dock.h','Orbit.h'
$payload = foreach ($name in $files) { Join-Path $variant $name }
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\airlock-proof\Test-TransitionRoom.ps1' -ScriptArgs '-Docked','-Film','-DockTarget','TheDen','-ShipEdge','Flush','-MatchChamberLights' -Payload $payload -Purpose 'Compare the three chamber lights with the original Den film' -TimeoutMinutes 8 -Wait
```

Run the normal film scorer and use `python -B tools/airlock-proof/entry_exposure.py <run folder>` for read-only JSON diagnostics. It uses the same central crop, sample spacing and peak frame as the scorer. Compare the preceding frame to both the changed frame and the median image 500–1000 ms later. `meanChange` is signed. `absoluteChange` averages absolute pixel differences. `toneErrorBound` is a lower bound on that error after any single order-preserving grayscale correction of the chamber at fixed pixels. Reflections, view shifts and different visible surfaces can also contribute. Exit 2 flags missing evidence or entrance gaps of 100 ms or more. Exit 0 means measurements are available, independent of the visual verdict.

Run `20261231-153708-101` at `d42b639` compared with `20261231-141957-491`. The master, corrected floor, observer, height scorer from the last replay, save and capture sizes matched. Stops differed by 26 mm outbound and 21 mm on return. Values below are grayscale levels out of 255. The visual limit remains below 10.

| Origin | Lights | Signed mean | Recorded peak | Held difference | Threshold vs room screenshots |
| --- | --- | ---: | ---: | ---: | ---: |
| Silent Runner | Original | +28.20 | 72.12 | 71.91 | 56.56 |
| Silent Runner | Matched | −53.46 | 58.81 | 59.36 | 84.25 |
| The Den | Original | +65.84 | 71.59 | 70.97 | 67.89 |
| The Den | Matched | −20.07 | 49.87 | 50.10 | 51.25 |

**The lights contribute to the jump. Matching them reverses its sign and leaves both entries outside the limit.** A 215.15 ms gap spans the matched ship entry, so its peak comparison is incomplete. Both Den entries have coverage. With matched lights the far door darkened by 56.08 levels on return while both vents brightened by about 20. A single global grayscale correction would still leave at least 37.05 levels of error there. Keep the remaining ceiling, reflection and door differences separate from a brief exposure adjustment. Neither exit passed. No blanks were detected in 844 frames.

All four native transfers completed. Docking and both links held for 53/53 observations, both models remained loaded, orbit was retained twice, the return restored Wolf and requested undocking succeeded. **The unchanged height check failed** on line 208. The landing was at −2763.6 mm outside the single new descent start. Landing error was +0.589 mm, then a sample at −2338.7 mm fell 13.756 mm below the original range. Keep this separate from the lighting result. The run removed all four temporary directories.

See `entry-lighting/Lighting-comparison.html`, `Lighting-comparison.md` and `fixture.json` in the matched run, plus `outbound.mp4`, `return.mp4` and `visibility.json`. The Eye recordings at `20261230-203730-782` and `20261230-205950-719` also show persistent regional changes with no measured local position shift. They provide context only.

### Isolating the chamber environment map

Keep the original 5k lights and `blackcube.dds` as the control. For a requested repeat of the map experiment, use the same filmed Flush setup above. Build with `python -B tools/airlock-proof/chamber_lights.py --ship-cubemap`, substitute `OSFChamberCubemap.esm` for `OSFChamberLights.esm` in the pinned payload and replace `-MatchChamberLights` with `-ChamberCubemap`. The switches are mutually exclusive. Only chamber CELL 000802's XEMP changes. The test uses the stock `Cell_ShipInteriorCube.dds` path from MenuLightGen 00092C81 as a brighter probe. The Den CELL 002AB8F0 has no explicit XEMP. The live ship's effective map remains unverified.

Run `20261231-154740-261` at `e52303b` compared with the original-light control `20261231-141957-491`. The map lifted the darker areas of the ceiling reflections most. The table gives grayscale levels out of 255. Ceiling change compares the region just before the recorded step with the same region in the median image 500–1000 ms later. Peak is the original scorer's absolute frame change across the central view.

| Entry from | Original ceiling change | Test ceiling change | Original peak | Test peak |
| --- | ---: | ---: | ---: | ---: |
| Silent Runner | −104.20 | −34.97 | 72.12 | 56.84 |
| The Den | +92.49 | +118.81 | 71.59 | 82.00 |

The held ceiling brightened by 77.04 and 28.31 levels between runs, while the far door brightened by only 1.65 and 4.84. Stops differed along the passage by 13.6 and 26.4 mm. Earlier original-map screenshots within 5 mm along that axis also showed darker ceilings. The map contributes to the mismatch, but the replacement worsened the return. Both exits also failed at 127.83 and 94.52. No blanks were detected in 755 frames. The largest gap near a transfer was 88.99 ms.

All four moves completed. Docking, both links and both models held for 51/51 observations. Orbit was retained twice, the system correction restored Wolf and intentional undocking succeeded. All four temporary directories were removed. **Height failed independently** with the unchanged scorer. The Den landing was at −2751.2 mm with +0.117 mm error. This differs from the surveyed −2737.6 mm descent start. Line 194 measured +21.1 mm at −2405.5 mm against a lower bound of +34.299 mm, an error of −13.199 mm.

See `entry-cubemap/Cubemap-comparison.html`, `Cubemap-comparison.md`, `reflections.json` and `fixture.json` in the new run folder, alongside the two MP4s and `visibility.json`. The baseline and comparison films use the same observer, deck and visual checks.

### Isolating the chamber's fixed exposure

Keep EV4, the original 5k lights and `blackcube.dds` as the control. For a requested filmed Flush comparison, build with `python -B tools/airlock-proof/chamber_lights.py --exposure-ev2`. In the light comparison recipe use `OSFChamberEV2.esm` in place of `OSFChamberLights.esm` and `-ChamberEV2` in place of `-MatchChamberLights`. The three experiments are mutually exclusive.

Only the chamber CELL 000802 (XCIM) and its post-effect volume 0008B7 (XVL2) switch from 0007CCC9 to 0003605E. Both endpoint volumes retain EV4. The two stock IMGS records use fixed exposure. Their 6,088-byte REFL settings differ by one byte in a float that changes from 4.0 to 2.0. Both chamber selectors changed together, so the comparison cannot establish priority or which image space the renderer applied.

Run `20261231-160432-166` at `ea0b559` compared with EV4 control `20261231-141957-491`. Peaks and held differences are absolute grayscale changes on the same central crop. The hold uses the median image 500–1000 ms after entry. The last column compares the chamber means in independent 1920 × 1080 screenshots.

| Entry from | EV4 peak | EV2 peak | EV4 held | EV2 held | EV2 minus EV4 chamber mean |
| --- | ---: | ---: | ---: | ---: | ---: |
| Silent Runner | 72.12 | 68.20 | 71.91 | 67.89 | +2.35 |
| The Den | 71.59 | 70.81 | 70.97 | 70.77 | +0.32 |

**EV2 left both jumps in place.** The ship-side ceiling darkened by 97.62 levels while both vents brightened by about 65. From The Den the ceiling brightened by 93.35. The held far door stayed within 0.1 level of EV4 in both directions. Stops differed by 68.2 and 27.3 mm along the passage. In the first EV2 attempt the ship-side stop was only 5.9 mm from the control and chamber means differed by 0.08. There is no clear broad response to the preset change. Check effective image-space selection before tuning exposure further.

Both exits failed at 84.11 and 76.57. No blanks were detected in 807 frames. The largest gap near a transfer was 62.49 ms. All four native moves completed. The dock, both stock links and both models held for 53/53 observations. Orbit was retained twice, the return corrected Narion to Wolf and requested undocking worked. **Height failed independently** with the unchanged 10 mm limit. The Den landing at −2805.8 mm had +1.652 mm error. During descent line 189 measured +27.300 mm at −2425.1 mm against a lower bound of +41.764 mm, an error of −14.464 mm.

Exclude attempt `20261231-155949-481` from the film comparison. A 333.39 ms ship entry gap and only two outbound hold samples left coverage incomplete. The covered return peak was 70.28. Height was unverified at −2731.7 mm outside the surveyed range. Both attempts removed all four temporary directories. See `entry-exposure/Exposure-comparison.html`, `Exposure-comparison.md`, `preset-checks.json`, `cross-run.json` and `partial-run.json` in the repeat's folder alongside both MP4s and `visibility.json`.

### Reading the renderer's exposure at both entrances

The private trace is optional. Keep the pinned Flush RoomObserver. For a fresh build use `xmake build -y RoomExposure`. Pin `build/airlock-proof/RoomExposure.dll` and `tools/airlock-proof/observer/RoomExposure.cpp` alongside the Flush files. Reuse the same binaries for both films.

- For the original EV4 chamber use `-Docked -Film -DockTarget TheDen -ShipEdge Flush -TraceExposure` with only `OSFDockedRoom.esm` enabled in the fixture.
- For EV2 add `-ChamberEV2` and pin `OSFChamberEV2.esm`. Omit both to restore EV4. Neither trace accepts the light or cubemap override.

The runner verifies the Steam executable, Address Library and loaded DLL, retains the process-specific mapping through shutdown and saves `exposure.bin`. No trace DLL is installed in normal profiles.

Run the usual film scorer, then `python -B tools/airlock-proof/renderer_exposure.py <run folder>` in the same environment. Redirect its JSON to `renderer-exposure.json`. Exit 0 means the entrance observations are covered. Exit 2 flags missing or ambiguous coverage. The replay pairs each fixed or camera calculation with the view constant on its own render thread. It requires one scene before the change, one after it and a single handoff across the combined window with gaps below 100 ms. The time origin is the peak recorded change. See OSF RE `rendering.doorway_portals` at `0c74bff` for the verified call sites and limits.

Run `20261231-161839-732` at `b27bd60` with replay `29c7c09` compared to the previous EV2 film `20261231-160432-166`. The room, floor, EV2 override, original observer, save, film dimensions and height scorer matched. All 44,542 trace records were read.

| Entry from | Last EV4 view (ms) | First EV2 view (ms) | EV2 chamber views | Previous peak | Traced peak | Traced held |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Silent Runner | −128.54 | −36.49 | 373 | 68.20 | 66.36 | 66.22 |
| The Den | −49.78 | −16.48 | 371 | 70.81 | 70.33 | 70.41 |

**Both thresholds used fixed EV4 and both chamber visits used fixed EV2.** The galaxy cell lookup alone would have suggested automatic exposure. In the chamber the resolved form was 0003605E and the base settings, lighting input and renderer agreed. The published multiplier changed from 0.05208333 to 0.20833333. Each exit briefly showed two automatic samples before EV4 resumed. CPU samples and film frames share a clock. These timings cannot identify an individual GPU presentation or distinguish the chamber cell from the volume since both select EV2.

Both exits failed visually at 104.83 and 81.26. No blanks in 782 frames. Maximum transfer gap 80.80 ms. All four native transfers completed with no intervention, load or fade. Both models, placements, dock and original links held through 54/54 observations. Orbit held twice, the return restored Wolf, intentional release succeeded and all four temporary directories were removed. **The unchanged height check failed** during The Den descent. Landing error was +0.136 mm at −2751.7 mm. At −2451.9 mm line 194 measured +28.700 mm against a lower bound of +46.473 mm, an error of −17.773 mm. See `renderer/Renderer-exposure.html`, both MP4s and `visibility.json` in the trace run.

### Original EV4 with the same renderer observer

Run `20261231-164453-781` at `07b2802` repeated the traced EV2 run `20261231-161839-732` without `OSFChamberEV2.esm`. This restored 0007CCC9 in the chamber cell and volume. Both DLLs, Flush room and mesh, save, walk script, film dimensions and deck scorer matched. The first EV4 attempt `20261231-163947-552` stopped at outbound recorder shutdown. Its transfer gaps were 249.97 and 287.83 ms. It contributes no measurements to the comparison.

**The brightness jump persisted with fixed EV4 on both sides of each entrance.** All 38,424 trace records decoded. The base settings, lighting input and published views agreed through both scene changes. All 312 outbound and 282 return chamber views held the threshold multiplier of 0.05208333. The EV2 chamber had used 0.20833333 in all 744 views. Maximum EV4 view gaps were 86.30 and 34.61 ms. Both replays passed coverage.

| Entry from | EV2 peak | EV4 peak | EV2 held | EV4 held | EV2 exit | EV4 exit |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Silent Runner | 66.36 | 67.76 | 66.22 | 67.92 | 104.83 | 105.71 |
| The Den | 70.33 | 70.87 | 70.41 | 70.53 | 81.26 | 102.21 |

The central crop in the independent 1080p chamber screenshots changed by −0.88 and −0.30 levels from EV2 to EV4. Stops differed by 30.2 and 14.8 mm. Small differences cannot be attributed to the preset alone. In the EV4 ship-side film the ceiling darkened from 167.45 to 53.40 while the left vent brightened from 99.42 to 152.51 during the hold. From The Den the ceiling brightened from 97.80 to 193.13. Changing the fixed preset alone cannot resolve this mismatch. The trace does not identify the cause of the surface differences.

Each exit again had two automatic views. On the ship return the EV4 film captured a single bright frame with mean 227.55 before settling near 189. The EV2 film settled near 190 without capturing that spike. This explains the larger recorded peak, although timing alone cannot distinguish sampling from a rendering change. Both views and all four transfer peaks failed the visual checks. No blanks in 807 frames. Maximum transfer gap 55.92 ms.

All four native transfers completed without intervention, loading or fade. Both models, poses, dock and original links held through 49/49 observations. Orbit held twice, the return corrected Narion to Wolf and intentional undocking cleared the partner and links. All four temporary directories were removed.

**Live result blocked on deck coverage.** The Den landing at Y −2721.5 mm was 10.5 mm along the passage beyond the last surveyed landing at −2732.0 mm. Height remains unverified at the unchanged 10 mm vertical limit. This run cannot confirm or clear the EV2 descent error. See `ev4-comparison/Exposure-comparison.html`, `ev4-comparison/comparison.json`, both MP4s, `renderer-exposure.json` and `visibility.json` in the EV4 run.

### Reading the full renderer scene state at both entrances

To diagnose why fixed EV4 on both sides still left 67–71 level discontinuities (and why EV2 changed chamber brightness by less than 1 level), build the separate read-only `RoomRenderState` observer (`xmake build -y RoomRenderState`). Keep the pinned Flush control files (`OSFDockedRoom.esm`, `Floor.nif`, `RoomObserver.dll`, original 5k chamber lights, `blackcube.dds` and `0007CCC9`) untouched. Pin `build/airlock-proof/RoomRenderState.dll` and `tools/airlock-proof/observer/RoomRenderState.cpp` alongside the Flush payload and pass `-Docked -Film -DockTarget TheDen -ShipEdge Flush -TraceRenderState` (mutually exclusive with `-TraceExposure` and all lighting override switches).

The observer installs two read-only passthrough hooks inside `SceneSetupRenderPass_Prepare` (`ID 140411 +0x1CF4` and `+0x3789`) on Steam 1.16.244.0 / Address Library v21 and writes `render-state.bin` on shutdown. Replay with `python -B tools/airlock-proof/renderer_state.py <run folder>` (exit 0 requires full film coverage, single scene before and after entry, single handoff with gaps under 100 ms, and all validity flags set). See OSF RE `rendering.doorway_portals` for the verified per-light EV clamp pipeline, `HDRComposite` post-process tables and `SPerSceneConstants` offsets.

Run `20261231-182256-338` at `fe2c61b`/`daf760c` captured all 12,384 view samples with every validity flag set (`0xFF`, 100% bit-exact match between published `view->bindings+0x100` and `SPerSceneConstants+0x1370`). Exclude attempt `20261231-181510-571` from the complete comparison because `OSFTestInput.exe` exited abnormally while closing `crossing-B` before the return walk and undock check; its 10,655 decoded samples showed the exact same scene-state diffs across both crossings.

| Renderer input | Silent Runner (`01000002`) | The Den (`01000002`) | Chamber (`01000001`) |
| --- | --- | --- | --- |
| Fixed exposure (`values[1]`) | EV4 (`0.05208333`) | EV4 (`0.05208333`) | EV4 (`0.05208333`) |
| Tonemapper (`SceneLightingDB+0x140+0x68`) | `Hable` (`3`, flags `3`) | `Hable` (`3`, flags `3`) | `ACESReference` (`1`, flags `1`) |
| Active 3D LUT (`SceneLightingDB+0x130`) | `lgt_lut_int_shipkit_curve.dds` (w=1) | `lgt_lut_space_curve.dds` (w=1) | Neutral engine default (w=1) |
| Reflection probes (`ReflectionProbeDescData[0]`) | 16 (`[2]=1`, `[8]=1000.0`) | 10 (`[2]=1`, `[8]=1000.0`) | 0 (`[2]=0`, `[8]=0.0`) |
| IBL cubemap (`SceneNodeDB+0x138`) | `cell_spacecube.dds` | `cell_spacecube.dds` | `blackcube.dds` |
| Active lights (`view->bindings+0x98`) | 215 (212 EV-clamped 3.5, 1 directional) | 134 (133 EV-clamped 3.5, 1 directional) | 3 (3 EV-clamped 3.5, 0 directional) |
| `GlobalLightData[0]` | `1376256` (`0x150000`) | `1376256` (`0x150000`) | `0` |
| `SceneRenderSettings.flags0` | `00000F0D8246FB7E` (bit 14 on, 33 off) | `00000F0D8246FB7E` (bit 14 on, 33 off) | `00000F0F8246BB7E` (bit 14 off, 33 on) |
| Cinematics (`SHDRCompositeData`), Diffuse GI (`SIndirectLightingData`, `ProbeRenderData`), Volumetrics | Identity / identical | Identity / identical | Identity / identical |

**Four concrete scene-level differences change simultaneously at every chamber entry, while exposure, cinematics, diffuse GI and volumetrics remain identical:**

1. **Tonemapper and 3D LUT switch (`Hable` + curve LUT → `ACESReference` + neutral LUT).** Stock `0007CCC9` (`LGT_LUT_Int_NoLut_Ev4`) sets `OverrideToneMapping = 0` and an empty LUT. In the endpoint post-effect volumes it overrides only fixed exposure and inherits the host's `Hable` tonemapper and LUT (`lgt_lut_int_shipkit_curve.dds` on Silent Runner, `lgt_lut_space_curve.dds` on The Den). As the chamber CELL's base `XCIM`, it has nothing underneath to inherit and drops to `ACESReference` + neutral LUT. Evaluating the exact DXIL `HDRComposite` tonemapper curves at equal linear radiance predicts a **+44 to +86** grayscale lift across midtones and highlights — matching the observed vent (`+59.9` ship, `+106.2` Den) and far door (`+43.1` ship, `+18.6` Den) brightenings.
2. **Reflection probes drop from 16 (Silent Runner) or 10 (The Den) to 0, and IBL fallback switches from `cell_spacecube.dds` to `blackcube.dds`.** Losing Silent Runner's 16 local reflection probes plus `cell_spacecube.dds` explains why the glossy ceiling darkened from `167.81` to `57.55` (`−110.26`) on ship entry while diffuse vents brightened by `+60`.
3. **Direct lights switch from 215 (ship) / 134 (Den) with a directional light and `3 × 1k` passage lights (`000027BB`) to only `3 × 5k` chamber lights (`002997EA`) with no directional light.** Almost every light on both sides (`212/215`, `133/134`, `3/3`) carries a `DAT2` per-light EV clamp at `3.5` (packed with bit 26 by `GPU_LightPacker` `ID 144174`), which overrides camera exposure in `LightCoarseCullingCompaction` and explains why changing the chamber from EV4 to EV2 shifted adapted luminance 4× with less than 1 level of screenshot brightness change.
4. **`SceneDB+0x108` render flags toggle exterior bit 14 off and bit 33 on** when leaving the galaxy-backed endpoint scene (`01000002`) for the isolated interior chamber scene (`01000001`).

Both entrance films passed video and renderer coverage (`427` and `424` frames, `0` blanks, max film gap `87.13 ms`, max renderer gap `93.87 ms` outbound and `43.11 ms` return). Entrance peaks reproduced the EV4 control (`67.50` / held `67.43` from Silent Runner; `70.67` / held `70.42` from The Den; exits `82.80` and `115.69`). All four native transfers completed without intervention, loading or fade; docking, both links and both exterior models held through 57/57 observations (`maxMeters = 0.0`, `maxRadians = 4e-6`), orbit was retained twice, the return corrected Narion to Wolf, intentional undocking succeeded and all four temporary directories were removed. **Height failed independently** during The Den descent (`−10.397 mm` at local Y `−2469.0 mm`, log line 195; landing error was `−0.012 mm` at `−2747.8 mm`). Limits: this read-only capture proves CPU/DB and `SPerSceneConstants` inputs only; individual reflection-probe texel content, per-light spatial attenuation inside the passage and the effect of toggling bits 14/33 are not isolated by observation alone. See `renderer-state.json` and `visibility.json` in `20261231-182256-338-DockedTransitionRoom`.

### Isolating the chamber tonemapper and 3D LUT

Keep EV4 (`0007CCC9`), the original 5k lights (`002997EA`) and `blackcube.dds` as the control. To isolate the `Hable` + 3D LUT switch measured above, build `OSFChamberTonemap.esm` with `python -B tools/airlock-proof/chamber_lights.py --tonemap` (requires `STARFIELD_DATA` or `--data` pointing to `Starfield.esm`, SHA-256 `6433BB6B6E5259579AD0111995BAF41CFF437D9663DCD828D86184D0979190C7`). The override defines one local `IMGS` (`02000805`, `OSFChamberTonemapEV4`) that clones stock `0007CCC9` byte-for-byte except for patching `OverrideToneMapping = 1`, `Hable` (`[1.0, 0.02, 0.5, 0.3, 9.9, 0.8, 0.3]`) and `Effects\LUTs\LGT_LUT_Space_curve.dds` from `0009A68A`. Only chamber CELL `04000802` (`XCIM`) and its volume `0008B7` (`XVL2`) select `02000805`; endpoint volumes, lights, `blackcube.dds`, `Floor.nif` and pinned `RoomObserver.dll` remain untouched. Run with `-Docked -Film -DockTarget TheDen -ShipEdge Flush -ChamberTonemap -TraceRenderState` and pin `OSFChamberTonemap.esm` alongside the Flush + `RoomRenderState` payload.

Run `20261231-184919-865` at `a00827c` compared directly with the EV4 control trace `20261231-182256-338`. All 12,563 renderer samples decoded with `0xFF` validity flags. On both crossings the renderer verified bit-exact `Hable` (`flags=3`, `[1.0, 0.02, 0.5, 0.3, 9.9, 0.8, 0.3]`) on both sides and `lgt_lut_space_curve.dds` (`weight=1.0`) in the chamber (matching The Den 1:1 while Silent Runner retained `lgt_lut_int_shipkit_curve.dds`), with fixed EV4 (`0.05208333`), `SHDRCompositeData`, diffuse GI, volumetrics, `blackcube.dds`, 3 lights and 0 reflection probes unchanged from the EV4 control. Exclude incomplete attempts `20261231-183945-565` (recorder exit crash closing `crossing-A`; 12,640 valid samples, ship peak `45.47` / held `45.96`) and `20261231-184429-908` (recorder exit crash closing `crossing-B`; 12,025 valid samples, ship peak `48.16` / held `48.27` with `69.49 ms` film gap, Den peak `44.17` / held `44.45` with `38.72 ms` film gap) from the complete comparison; both reproduced the identical renderer state and magnitude reduction.

| Entry from | EV4 peak / held | Tonemap peak / held | EV4 signed mean | Tonemap signed mean | Tone error bound (EV4 → Tonemap) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Silent Runner | 67.50 / 67.43 | 45.25 / 45.59 | +19.06 | −27.15 | 27.13 → 29.56 |
| The Den | 70.67 / 70.42 | 44.46 / 44.44 | +63.10 | +4.29 | 38.78 → 38.21 |

**Matching the chamber tonemapper (`Hable`) and Space LUT cut the entrance discontinuity by 22 levels on Silent Runner and 26 levels on The Den, and collapsed The Den's signed mean brightness shift from `+63.10` to `+4.29`.** Regional changes on the 0–255 grayscale scale isolate what remains:

- **Silent Runner (`A`):** Far door dropped from `+43.09` (`192.08 → 235.17`) to **`+0.06`** (`187.42 → 187.48`). Vents dropped from `+60.0` to **`−15.4`** (`90.14 → 74.71`). The bare glossy ceiling darkened further (`159.37 → 31.45`, **`−127.92`**) because the chamber has 0 reflection probes and `blackcube.dds` vs. Silent Runner's 16 probes and `cell_spacecube.dds`.
- **The Den (`B`):** Matte lining ceiling and vents dropped by ~60% (`+92.27 → +36.54`, `+106.2 → +43.2`), while the far door shifted `+18.63 → −28.92` (`216.42 → 187.50`). Because 37.1% of pixels brightened (`5k` chamber lights vs. `1k` endpoint lights on the matte lining) while 50.3% darkened (far door and reflections losing Den's 134 lights, 10 probes and `cell_spacecube.dds`), the isotonic `toneErrorBound` stayed at `38.21` — proving no further global tone/exposure/LUT curve alone can reduce The Den error below ~38 levels.

All four native transfers completed with zero intervention, loading or fade; docking, both links and both exterior models held for 56/56 observations (`maxMeters = 0.0`, `maxRadians = 4e-6`), orbit was retained twice, Narion was corrected to Wolf, intentional undocking succeeded and all four temporary directories were removed. No blanks in `406 + 440` frames; exits were `77.37` and `101.11`. Coverage caveat: `crossing-A` had a single `104.32 ms` film gap at transfer (`renderer_state.py` exited 2 on `videoCovered` while all three renderer intervals stayed under `90.31 ms`; excluded attempt `184429-908` had `69.49 ms` on `crossing-A` with matching `48.16 / 48.27` levels), and `crossing-B` passed both film (`57.17 ms`) and renderer (`42.86 ms`) coverage. **Height failed independently** during The Den descent (`−18.203 mm` at local Y `−2449.7 mm`, log line 195; landing error `−0.042 mm` at `−2740.3 mm`). See `visibility.json` and `renderer-state.json` in `20261231-184919-865-DockedTransitionRoom`.

### Isolating the chamber's live fallback cubemap (`Cell_SpaceCube.dds`)

Keep EV4 (`0007CCC9`), the original 5k lights (`002997EA`) and `blackcube.dds` as the control. To isolate the `SceneNodeDB+0x138` IBL fallback switch observed in `20261231-182256-338`, build `OSFChamberSpaceCube.esm` with `python -B tools/airlock-proof/chamber_lights.py --space-cubemap` (SHA-256 `59E552D5B054710790854B21E1959FAD646929249592EA6E08B16B6CE642EFD4`). The override changes only chamber CELL `04000802`'s `XEMP` from `blackcube.dds` to `Data\Textures\Cubemaps\Cell_SpaceCube.dds` (the exact live fallback cubemap reported on both Silent Runner and The Den); `0007CCC9`, 5k lights, `Floor.nif` and pinned `RoomObserver.dll` remain untouched. Run with `-Docked -Film -DockTarget TheDen -ShipEdge Flush -ChamberSpaceCube -TraceRenderState` and pin `OSFChamberSpaceCube.esm` alongside the Flush + `RoomRenderState` payload.

Run `20261231-190853-893` at `9aeff8d` compared directly with the EV4 control trace `20261231-182256-338`. All 11,083 renderer samples decoded with `0xFF` validity flags and `renderer_state.py` exited 0 (full video and renderer coverage on both crossings: max film gaps `96.55 ms` / `64.00 ms`, max renderer gaps `85.88 ms` / `36.15 ms`, zero blanks in `405 + 458` frames). On both crossings the renderer verified `SceneNodeDB+0x138` `ibl.tex0 = textures/cubemaps/cell_spacecube.dds` (`3B332C26/5A5EF9B0.dds`) unchanged across `01000002 → 01000001`, while fixed EV4 (`0.05208333`), `ACESReference` + neutral LUT, 3 × 5k chamber lights, 0 reflection probes, `SHDRCompositeData`, diffuse GI and volumetrics matched the EV4 control. Exclude incomplete attempt `20261231-190433-055` from the complete comparison because `OSFTestInput.exe` exited abnormally while closing `crossing-A`; its 9,563 valid samples verified the identical `cell_spacecube.dds` parity and reproduced the outbound ship peak/held (`58.54 / 58.55`, ceiling `169.62 → 121.78`).

| Entry from | EV4 ceiling (`blackcube`) | SpaceCube ceiling | EV4 peak / held | SpaceCube peak / held | Tone error bound (EV4 → SpaceCube) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Silent Runner | 167.81 → 57.55 (−110.26) | 167.08 → 127.18 (−39.90) | 67.50 / 67.43 | 59.56 / 59.54 | 27.13 → 26.00 |
| The Den | 90.93 → 183.20 (+92.27) | 96.65 → 212.35 (+115.70) | 70.67 / 70.42 | 82.41 / 82.35 | 38.78 → 33.48 |

**Matching the live fallback cubemap recovered +69.63 grayscale levels on Silent Runner's bare glossy ceiling (cutting the ceiling drop by 64%, from −110.26 to −39.90), closely matching the earlier `Cell_ShipInteriorCube.dds` probe (`132.63`, peak `56.84`), while leaving ~40 levels of ship ceiling deficit and lifting The Den's chamber lining further under `ACESReference`.** Regional breakdown (0–255 grayscale):

- **Silent Runner (`A`):** Held ceiling jumped `57.55 → 127.18` (delta `−39.90`); `walk-A` screenshot mean error dropped `56.92 → 42.05`. Vents (`+68.35 / +71.17`) and far door (`+44.34`) stayed elevated because `ACESReference` + neutral LUT remained active. Even under the brighter `ACESReference` curve, matching `cell_spacecube.dds` left the glossy ceiling `39.90` levels darker than on Silent Runner, isolating the remaining reflection loss to Silent Runner's 16 local reflection probes.
- **The Den (`B`):** Held ceiling (`183.20 → 212.35`, delta `+115.70`), vents (`+117.86 / +119.57`) and far door (`+26.05`) brightened further because `ACESReference` + neutral LUT and the 3 × 5k chamber lights remained active; `94.2%` of pixels brightened vs. `3.0%` darker, lowering `toneErrorBound` from `38.78` to `33.48`. Exits were `116.05` and `101.91`.

All four native transfers completed without intervention, loading or fade; docking, both links and both exterior models held for 51/51 observations (`maxMeters = 0.0`, `maxRadians = 4e-6`), orbit was retained twice, Narion was corrected to Wolf, intentional undocking succeeded and all four temporary directories were removed. **Deck height passed independently** (`stock-relief`, `maxObservedErrorMm = 9.127 mm` under the 10 mm limit; Den arrival at `−2818.3 mm` had `+1.144 mm` error). See `visibility.json` and `renderer-state.json` in `20261231-190853-893-DockedTransitionRoom`.

### Isolating a native chamber reflection probe (`XVL2+0x24 = 1`)

Keep EV4 (`0007CCC9`), the original 5k lights (`002997EA`) and `blackcube.dds` as the control. Offline verification of `AttachReflectionProbe` (`ID 63499`, `0x140B5A3F0`) and the `XVL2` loader (`0x14055AFB0`) confirmed that `PostEffectVolume` (`00000043`) attaches a live reflection probe when `XVL2+0x24` bit 0 (`ExtraData 0xE4 +0x50 & 1`) is set, and that `0008B7`'s existing `VLMS` box (`Z [−0.15, +2.45]`) already encloses both the `0x1E0501` lining (`Z [−0.01, +2.20]`) and the `BKit_Floor04x04_01` ceiling underside (`Z = 2.25 m`, `OBND z [−1.0, 0.0]`). Build `OSFChamberReflectionProbe.esm` with `python -B tools/airlock-proof/chamber_lights.py --reflection-probe` (SHA-256 `C2562E1DB8D55763D5572EAFEE0F6925D68E159D41486D61527922C3B4DF424A`), which flips only `XVL2+0x24` from `0` to `1` on chamber volume `0008B7`. Run with `-Docked -Film -DockTarget TheDen -ShipEdge Flush -ChamberReflectionProbe -TraceRenderState` and pin `OSFChamberReflectionProbe.esm` alongside the Flush + `RoomRenderState` payload.

Run `20261231-193239-910` at `5fa9f14` compared directly with EV4 control `20261231-182256-338`. All 10,642 renderer samples decoded with `0xFF` validity flags and `renderer_state.py` exited 0 (full video and renderer coverage on both crossings: max film gaps `69.79 ms` / `49.04 ms`, max renderer gaps `92.51 ms` / `38.33 ms`, zero blanks in `472 + 429` frames). On both crossings the renderer verified `ReflectionProbeDescData[0]` jumped from `0` to **`1`** inside `Scene 01000001` (`[2]`/`[8]` stayed `0`/`0.0`), while fixed EV4 (`0.05208333`), `ACESReference` + neutral LUT, `blackcube.dds`, 3 × 5k chamber lights, `SHDRCompositeData`, diffuse GI and volumetrics stayed identical to the EV4 control.

| Entry from | EV4 ceiling (f0 / held) | ReflProbe ceiling (before → f0 → held) | EV4 peak / held | ReflProbe peak / held | Held vs. Frame 0 (`heldVsRoom`) | Tone error bound (EV4 → ReflProbe) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Silent Runner | `57.55 / 57.55` | `165.93 → 59.77 → 213.90` | `67.50 / 67.43` | `66.79 / 73.28` | `51.88` | `27.13 → 18.20` |
| The Den | `183.88 / 183.20` | `92.72 → 185.89 → 233.40` | `70.67 / 70.42` | `70.32 / 94.69` | `31.50` | `38.78 → 36.97` |

**Enabling a single live reflection probe completely eliminated Silent Runner's specular ceiling collapse even with `blackcube.dds` active, and exposed a 1-frame (`21–33 ms`) cold-probe startup transient:**

- **Steady-state specular recovery (`held`):** Silent Runner's held ceiling jumped **`+156.35` grayscale levels** over EV4 control (`57.55 → 213.90`, `+47.97` brighter than the ship's `165.93`), `walk-A` correlation jumped to `0.6744` (vs. `0.3998` with `SpaceCube`), and `toneErrorBound` fell to **`18.20`** (`98.8%` brighter vs. `0.7%` darker — all four regions shifted in the same direction because the probe captured the chamber's `3 × 5k`-lit interior under `ACESReference` + neutral LUT). On The Den (`B`), the live probe similarly lifted held ceiling (`183.20 → 233.40`) and vents (`206 → 226`) under `ACESReference` + `5k` lights (`97.2%` brighter vs. `1.6%` darker).
- **1-frame cold-probe capture transient (`Frame 0 → Frame 1`):** On `crossing-A`, Frame 0 (`f=247`, `t=+0.0 ms`) rendered with an unpopulated black probe (`ceiling = 59.77`, `mean = 160.49`, matching EV4 control `57.55`), then Frame 1 (`f=248`, `t=+20.8 ms`) jumped to `ceiling = 209.69` (`mean = 208.68`) and settled smoothly to `213.90` by `~300 ms`. On `crossing-B`, Frame 0 (`f=196`, `t=+0.0 ms`) matched EV4 control (`ceiling = 185.89`, `peak = 70.32`), then Frame 1 (`f=197`, `t=+33.3 ms`) jumped to `231.30` and settled to `233.40`. Any final continuity fix using a chamber reflection probe must account for this Frame 0 cold-probe state so the peak frame does not flash dark before Frame 1 populates.

All four native transfers completed without intervention, loading or fade; docking, both links and both exterior models held for 50/50 observations (`maxMeters = 0.0`, `maxRadians = 5e-6`), orbit was retained twice, Narion was corrected to Wolf, intentional undocking succeeded and all four temporary directories were removed. Exits were `155.38` and `108.65`. **Height failed independently** during The Den descent (`−19.259 mm` at local Y `−2424.3 mm`, log line 194; landing error `+0.604 mm` at `−2764.0 mm`). See `visibility.json` and `renderer-state.json` in `20261231-193239-910-DockedTransitionRoom`.

### Testing all four isolated chamber fixes together (`-ChamberCombined`)

Keep the EV4 control untouched. To evaluate all four individually proven chamber overrides simultaneously, build `OSFChamberCombined.esm` with `python -B tools/airlock-proof/chamber_lights.py --combined` (requires `STARFIELD_DATA`, SHA-256 `4F4EE23CF17CB6D2C73BB2FC4A75BF5D6296FF74BFD94F27341D4EA8ED998308`). The override applies only four changes inside chamber `04000802`: `IMGS 02000805` (`Hable` + `LGT_LUT_Space_curve.dds` at fixed EV4) on `XCIM` and `0008B7`, `Cell_SpaceCube.dds` on `XEMP`, `3 × 1k` passage lights (`000027BB`) on `0008B4–0008B6`, and `XVL2+0x24 = 1` (ReflectionProbe) on `0008B7`. Run with `-Docked -Film -DockTarget TheDen -ShipEdge Flush -ChamberCombined -TraceRenderState` and pin `OSFChamberCombined.esm` alongside the Flush + `RoomRenderState` payload.

Run `20261231-194331-927` at `e9ab390` compared against EV4 control `20261231-182256-338`. All 11,739 renderer samples decoded with `0xFF` validity flags and `renderer_state.py` exited 0 (full video and renderer coverage: max film gaps `84.04 ms` / `59.92 ms`, max renderer gaps `89.43 ms` / `40.11 ms`, zero blanks in `426 + 431` frames). The renderer confirmed simultaneous parity on fixed EV4 (`0.05208333`), `Hable`, `lgt_lut_space_curve.dds` (`weight=1`), `cell_spacecube.dds`, `ReflectionProbeDescData[0] = 1` and `3 × 1k` lights (`sumIntensity = 238.732` vs. `1193.662` with `5k` lights).

| Entry from | EV4 peak / held | Combined peak / held | Combined signed mean | `heldVsRoom` (ReflProbe → Combined) | Tone error bound (EV4 → Combined) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Silent Runner (`A`) | `67.50 / 67.43` | `87.40 / 90.68` | `−89.69` | `51.88 → 4.69` | `27.13 → 17.08` |
| The Den (`B`) | `70.67 / 70.42` | `58.57 / 63.67` | `−55.12` | `31.50 → 13.23` | `38.78 → 36.92` |

**Three key conclusions from `-ChamberCombined` and direct inspection of the threshold/chamber screenshots (`walk-A-threshold.png`, `walk-A-room.png`, `walk-B-threshold.png`, `walk-B-room.png`):**

1. **`Cell_SpaceCube.dds` eliminated the reflection probe's Frame-0 dark flash.** Pairing `Cell_SpaceCube.dds` with `XVL2+0x24 = 1` dropped `heldVsRoom` from `51.88` to **`4.69`** on Silent Runner (`f=231` Frame 0 `mean = 64.61`, `ceiling = 53.99` → `f=232` `+20.8 ms` `mean = 63.33`, `ceiling = 52.17` → held `49.57`) and from `31.50` to `13.23` on The Den (`ceiling 105.04 → 87.82 → 84.18`).
2. **Downgrading the chamber lights from `5k` to `1k` under `Hable` starved the chamber by ~5×.** Chamber `sumIntensity` dropped `1193.7 → 238.7`, darkening every surface far below both endpoints (`97.3%` darker on Silent Runner, `72.0%` darker on The Den; far door fell from `187.5` under `Hable + 5k` to `95.4–96.9` vs. `192.95` on Silent Runner and `216.52` on The Den), while Silent Runner `toneErrorBound` reached a new low of **`17.08`**. Neither endpoint passage is lit solely by its `3 × 1k` kit lights because stock endpoint lights sit directly inside both passages.
3. **The two endpoint passages differ sharply from each other in fog and local lighting, bounding what any single static chamber can match:**
   - **Silent Runner (`walk-A-threshold.png`, contrast `17.99`, ceiling `177.41`, door `192.95`):** Because `Kit A`'s `PostEffectVolume` leaves `FOGV = 0`, it inherits `HopeSpineAInt` `0002EA65`'s heavy warm fog (`FOGV 002DDDBB`, `ATM_Fog_Int_Heavy_Warm_Stnd_02`) illuminated by `10 × 50k` volumetric (`XLVD`) floor lights and `2 × 5k` overhead spots, washing the entire ship passage in pale green-white haze. (`Starfield.esm` provides stock `FOGV 00046F59` `ATM_Fog_None`.)
   - **The Den (`walk-B-threshold.png`, contrast `65.89`, ceiling `97.11`, door `216.52`):** Inherits only lite fog (`FOGV 0014775E`, `ATM_Fog_Int_Lite_White_Anim_02` from `00036272`) and clear air, with warm `8k` downward spotlight `00035118` inside `Kit B` casting a crisp grab-bar shadow onto the bright `216.52` far door. The two endpoints themselves are **`80.30` levels apart on the ceiling** and **`47.90` levels apart in contrast** — proving that chamber-only tuning alone cannot put both crossings under `< 10` without also addressing the endpoint passage fog/light overlap.

All four native transfers completed without intervention, loading or fade; docking, both links and both exterior models held for 49/49 observations (`maxMeters = 0.0`, `maxRadians = 4e-6`), orbit was retained twice, Narion was corrected to Wolf, intentional undocking succeeded and all four temporary directories were removed. Exits were `73.27` and `113.82`. **Height failed independently** during The Den descent (`−12.728 mm` at local Y `−2401.9 mm`, log line 210; landing error `+0.451 mm` at `−2760.0 mm`). See `visibility.json` and `renderer-state.json` in `20261231-194331-927-DockedTransitionRoom`.

### Combined chamber parity keeping the original `5k` lights (`-ChamberCombined5k`)

To isolate the `1k → 5k` chamber light regression from `-ChamberCombined` while keeping the EV4 control and both endpoints untouched, build `OSFChamberCombined5k.esm` with `python -B tools/airlock-proof/chamber_lights.py --combined-5k` (SHA-256 `513AA77D585D3FE1D0D71C82E4C02B64782AAD202F94541B227B613E92F32016`). Compared with `-ChamberCombined`, only the three chamber lights (`0008B4–0008B6`) remain on the control's `5k` base (`002997EA`) alongside `IMGS 02000805` (`Hable` + `LGT_LUT_Space_curve.dds` at fixed EV4), `Cell_SpaceCube.dds` (`XEMP`), and `XVL2+0x24 = 1` (ReflectionProbe on `0008B7`). Run with `-Docked -Film -DockTarget TheDen -ShipEdge Flush -ChamberCombined5k -TraceRenderState` and pin `OSFChamberCombined5k.esm` alongside the Flush + `RoomRenderState` payload.

Run `20261231-205208-703` at `01b9184` compared directly with EV4 control `20261231-182256-338` and `-ChamberCombined` `20261231-194331-927`. All 10,123 renderer samples decoded with `0xFF` validity flags and `renderer_state.py` exited 0 (full video and renderer coverage on both crossings: max film gaps `87.38 ms` / `49.35 ms`, max renderer gaps `90.94 ms` / `38.01 ms`, zero blanks in `469 + 431` frames). The renderer verified simultaneous chamber parity on fixed EV4 (`0.05208333`), `Hable`, `lgt_lut_space_curve.dds` (`weight=1`), `cell_spacecube.dds`, `ReflectionProbeDescData[0] = 1` and `3 × 5k` chamber lights (`sumIntensity = 1193.662`). Exclude incomplete attempt `20261231-204657-721` from the complete comparison because `OSFTestInput.exe` exited abnormally closing `crossing-A`; its partial outbound capture reproduced the same reduction (`peak = 26.21`, `held = 25.61`, ceiling `167.78 → 139.07`, vents `+12.0 / +12.4`, door `+15.4`).

| Entry from | EV4 peak / held | Tonemap (`5k`) | Combined (`1k`) | Combined5k (`5k`) | Combined5k signed mean | Combined5k `heldVsRoom` |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Silent Runner (`A`) | `67.50 / 67.43` | `45.25 / 45.59` | `87.40 / 90.68` | **`27.45 / 27.25`** | **`+9.59`** | **`4.30`** |
| The Den (`B`) | `70.67 / 70.42` | `44.46 / 44.44` | `58.57 / 63.67` | **`39.90 / 51.56`** | `+38.18` | `20.70` |

**Restoring the `5k` chamber lights alongside `Hable + Space LUT + Cell_SpaceCube.dds + ReflectionProbe` cut the Silent Runner discontinuity by 60% (`67.50 → 27.45`) with zero Frame-0 probe flash (`heldVsRoom = 4.30`), and exposed the exact remaining physical causes on each side:**

- **Silent Runner (`A`, `walk-A` meanError `38.18`, correlation `0.6466`, `toneErrorBound = 18.87`):** Both vents fell inside the `< 10` limit (`leftVent`: `99.36 → 107.10`, `+7.74`; `rightVent`: `99.66 → 106.32`, `+6.66`), the far door settled at `+17.65` (`189.44 → 207.09`), and the ceiling held at `−28.27` (`167.00 → 138.73`, recovering `+81.2` levels over EV4 control). The remaining haze/contrast mismatch is dominated by `Kit A` inheriting `HopeSpineAInt`'s heavy warm fog (`FOGV 002DDDBB`, `ATM_Fog_Int_Heavy_Warm_Stnd_02`) plus `lgt_lut_int_shipkit_curve.dds`.
- **The Den (`B`, `walk-B` meanError `46.80`, correlation `0.5899`, `toneErrorBound = 37.63`):** The far door fell inside the `< 10` limit (`216.44 → 208.31`, **`−8.13`**; Frame 0 `−6.57`), while the ceiling (`92.75 → 184.70`, `+91.95`) and upper vents (`97.83 / 92.58 → 171.46 / 166.06`, `+73.6 / +73.5`) remained far brighter in the chamber (`walk-B-room.png` cool-blue ceiling glare vs. `walk-B-threshold.png` warm downward spot). This isolates an **omnidirectional vs. downward-spotlight geometry mismatch**: The Den's `Kit B` uses `3 × 1k` omni lights (keeping upper foil/vents at `93–98`) plus downward `8k` warm spotlight `00035118` (lighting the door to `216.4`), whereas the chamber's `3 × 5k` cool **omnidirectional** lights sit `20 cm` below the `0x1E0501` foil ceiling (`z = 2.0` vs. `2.20 m`), blasting the ceiling/vents upward and feeding bright glare into the live reflection probe (`Frame 0: 148.09 → Frame 1: 183.88`).

All four native transfers completed without intervention, loading or fade; docking, both links and both exterior models held for 49/49 observations (`maxMeters = 0.0`, `maxRadians = 4e-6`), orbit was retained twice, Narion was corrected to Wolf, intentional undocking succeeded and all four temporary directories were removed. Exits were `84.32` and `101.88`. **Deck height remained unverified independently** because the Den arrival landed at local `Y = −2730.1 mm`, `1.9 mm` beyond the upper end of the surveyed range (`−2732.0 mm`). See `visibility.json` and `renderer-state.json` in `20261231-205208-703-DockedTransitionRoom`.

### Offline endpoint light and reflection-probe overlap audit

Read-only inspection of `Starfield.esm` for The Den (`CELL 002AB8F0`) and Silent Runner's fore spine module (`CELL 00227FCC`, `PackInShipPISMODHabHopeSpineAIntStorageCell`, aligned to `SMOD_Hab_Hope_Spine_A_INT` `001E0501` at `Kit A` local `(0, +0.4, +1.1609)`) explains both the reflection-probe count disparity and the spatial lighting split observed under `Hable`:

- **Reflection probes live on `PostEffectVolume` (`00000043`) via `XVL2` uint32 `+0x24`:**
  - The Den (`002AB8F0`) contains 16 `PostEffectVolume` records; exactly **10** set `XVL2+0x24 = 1` (matching live `ReflectionProbeDescData[0] = 10`) and 5 set `XVL2+0x24 = 4`. Reflection probe `00036254` (`pos (45.77, 32.19, 3.33)`, world `X [31.37, 60.17]`, `Y [20.29, 44.09]`, `Z [1.48, 5.18]`) and flag-4 volume `00036248` (`Y [23.40, 44.08]`) both completely enclose `Kit B` (`X [44.87, 47.13]`, `Y [39.3, 43.3]`, `Z [2.0, 5.25]`).
  - `HopeSpineAInt` (`00227FCC`) contains `PostEffectVolume` `0002EA65` (`XVL2+0x24 = 5` = `1 | 4`, `IMGS 0037D0B4` `LGT_LUT_ShipKit_HopeTech_Ev5` supplying `LGT_LUT_Int_ShipKIt_curve.dds`, `FOGV 002DDDBB`), enclosing `Kit A` (`Y_kit [−3.12, +3.92]`). One `XVL2+0x24 & 1` volume per assembled ship hab accounts for Silent Runner's `16` live reflection probes.
  - Chamber `04000802`'s `PostEffectVolume` `0008B7` sets `XVL2+0x24 = 0`, yielding `0` active reflection probes (`ReflectionProbeDescData[0] = 0`).
- **Stock endpoint lights sit inside both projected passages:**
  - In The Den (`002AB8F0`), `ref=00035118` (`LGT_SpaceStation_Spot_SS_Warm_015_8k`, downward pitch `−90°`) sits at `(46.00, 41.23, 4.85)` strictly **inside** `Kit B` (`0.40 m` below the ceiling), with two more `8k` spotlights (`00036766` at `0.88 m`, `00035114` at `0.97 m`) outside the side walls (`130` Den lights + `3 × 1k` `000027BB` + `1` directional = `134` live lights). This explains why Den's far door was `28.9` levels brighter than the chamber under `Hable` while the chamber's `3 × 5k` omni lights (`002997EA`) made the upper matte lining `36–44` levels brighter than Den's `3 × 1k` omni passage lights.
  - In `HopeSpineAInt` (`00227FCC`), two `5k` overhead spotlights (`00075DB7` at `kitPos (0, +0.39, +2.17)`, `00075DBF` at `(0, +3.64, +2.07)`) and ten `50k` floor-accent omni lights (`0.28 m` effective radius at `(±0.65, −0.06..+3.92, +0.02)`) sit inside `Kit A`.
- **Asymmetric lining geometry (`transition_room.py`):** Chamber `04000802` places one `0x1E0501` lining piece at `y = −1.6`, so `crossing-A` faces the bare glossy `BKit_Floor04x04_01` ceiling underside (highly sensitive to reflections) while `crossing-B` faces the matte `0x1E0501` lining (highly sensitive to diffuse light intensity).

### End-to-end airlock visual continuity (`-AirlockEnvelopeParity -AirlockContinuity`)

Keep the EV4 control (`OSFDockedRoom.esm`, `Floor.nif`, pinned `RoomObserver.dll`, `RoomRenderState.dll`) and `score_transition_room.py` / `deck_height.py` untouched. Extending parity from the chamber alone to the full mounted passage required two private layers kept strictly inside `tools/airlock-proof/`:

1. **Private override ESM `OSFAirlockEnvelopeParity.esm`** (`python -B tools/airlock-proof/chamber_lights.py --envelope-parity`, SHA-256 `1859834B1288DB856DB0D60AB67F6FD6EC0C5C889C268941CE3463302141A1BE`): applies identical `IMGS 02000805` (`Hable` + `LGT_LUT_Space_curve.dds` at fixed EV4), `ATM_Fog_None` (`00046F59`, weight `1.0`), local `ReflectionProbe` (`XVL2+0x24 = 1`), expanded `PostEffectVolume` boxes (`half = (1.65, 3.20, 1.90)` at `z = 1.40 m`) across all three airlock volumes (`000837`, `000878`, `0008B7`), and matches both endpoint passages' three lights to the chamber's `5k` base (`002997EA`).
   - Intermediate single-variable controls on The Den Flush isolated why all three pieces were required: `-AirlockVolumeParity` (`20261231-213829-076`, `7318ab3`, entries `44.78 / 42.93`) still had `1k` endpoint lights vs. `5k` chamber; `-AirlockLightParity` (`20261231-215022-868`, `e976acc`, entries `67.41 / 34.54`) still suffered foreign host light/probe overlap and narrow `VLMS` clipping; adding runtime `RoomContinuity` v1 on `-AirlockLightParity` (`20261231-222645-035`, `11d1f78`) cut Den entry to `25.52` while proving the narrow volume box still let host probes bleed onto the ceiling.
2. **Private runtime plugin `RoomContinuity.dll`** (`tools/airlock-proof/observer/RoomContinuity.cpp`, final commit `562afa0`, SHA-256 `DCA109A56738EDE8523457361E67AA7A4E9A32DAF69AE6600EE85D0823A25B33`, built with `xmake build -y RoomContinuity`, verified against Steam `1.16.244.0` / Address Library v21; engine proofs recorded in `OSF RE` `rendering.doorway_portals` at `10e3d9e`):
   - Non-destructively mutes overlapping foreign host `BSLight`s and isolates `VolumeDB` OBB-overlapping host `BSReflectionProbe`s and `BSDiffuseProbe`s inside the mounted airlock (zero `TESForm` / save mutation; restored on unmount).
   - Preserves the chamber's fixed-EV4 `IMGS` + `EnvData` across `MovePlayerToInteriorCell` (`ID 102642 +0x1F75/+0x1F88`) and `TESCell_GetEnvData(GalaxyCell)` (`ID 62677 +0x60`), drives rapid exposure convergence via `bAlwaysInstantEyeAdapt` (`ID 933208`) on airlock volume entry, and atomically copies live `PreExposure` (`SceneDB+0xF8`) across scenes on every handoff.
   - Eliminates Frame-0 `prb=0` dropouts and stale SH contamination: moves `RenderSceneSubGraph[100] ReflectionProbe` (`ID 835180`) to `[37]` (after `[36] Lighting`, before `[41] Probe` / `[43] Indirect`), sizes `AllocatePackedProbeBuffers` (`ID 140411 +0x1F9B`) and packs 6-face-queued Frame-0 probes in `ProbePack` (`ID 140411 +0x2164`), suppresses `forceResetFrame`, mirrors `0.01` hysteresis + transient `bFastCaptureMode` directly into `ReflectionProbeSettingsDB` (`ID 837388`, using the 22-bit COW column slot bound `< 0x400000`), steers `Sub30_AllocOrFreeProbeVramSlot` (`ID 142258 +0x1668`) so the arriving airlock probe reuses the departing airlock probe's converged EV4 VRAM slot (`exactMatch=1`), and unifies the `SceneNodeDB+0x138` Global IBL fallback on `Cell_ShipInteriorCube.dds` (`ID 69262`).
   - Suppresses host baked GI grid occlusion (`BuildIndirectHeader` `ID 140411 +0x2C79`, clearing `+0x8C` `bHasPrecomputedGI` and `+0x98` volume count only inside the mounted airlock — required on baked-GI stations like The Eye `0001285B` where `hasGi=1, volumeCount=49`) and filters transient Frame-0 non-EV-clamped exterior space lights (`> 500` lumens) at `GPU_LightPacker` (`ID 140411 +0x1DB0`) during the `500 ms` handoff window.

Run with `-Docked -Film -DockTarget TheDen` (or `TheEye`) `-ShipEdge Flush -AirlockEnvelopeParity -AirlockContinuity -TraceRenderState`, pinning `OSFDockedRoom.esm`, `Floor.nif`, `OSFAirlockEnvelopeParity.esm`, `RoomObserver.dll`, `RoomRenderState.dll` and `RoomContinuity.dll`.

**Final verified runs with identical `RoomContinuity.dll` (`562afa0`, SHA-256 `DCA109A567...`) on both stations** (`20270101-024809-640` The Den, `20270101-025735-553` The Eye; intermediate v8/v9/v10 runs `20270101-020549-485`, `20270101-021234-991`, `20270101-023418-826` confirmed each isolated step; excluded WGC recorder-exit crashes `20270101-015007-693`, `20270101-022723-944`, `20270101-025418-565`):

| Metric (0–255 grayscale) | Den EV4 control (`182256-338`) | Den v10 final (`024809-640`) | Eye Stage 5 control (`205950-719`) | Eye v10 final (`025735-553`) |
| --- | ---: | ---: | ---: | ---: |
| Entry A signed mean (`Ship → Room`) | `+19.06` | **`−1.89`** (held `−2.28`) | — | **`−2.16`** (held `−2.29`) |
| Entry B signed mean (`Station → Room`) | `+63.10` | **`+1.93`** (held `+2.82`) | — | **`−1.24`** (held `−1.55`) |
| Entry A `heldVsRoom` / `door` delta | `3.5 / +43.09` | **`3.00 / −0.13`** | — | **`2.84 / −0.31`** |
| Entry B `heldVsRoom` / `ceiling` delta | `3.1 / +92.27` | **`3.71 / +6.20`** | — | **`4.03 / +0.06`** |
| `walk-A` raw / shift-aligned (`+2.5 px`) | `56.92` (`r=0.33`) | `12.20` / **`8.02`** (`r=0.9498`) | `53.93` (`r=0.22`) | `11.99` / **`7.73`** (`r=0.9512`) |
| `walk-B` raw / shift-aligned | `67.89` (`r=0.24`) | `23.60` (`Δz=−15.3 mm`) | `33.67` (`r=0.55`) | `15.87` / **`8.82`** (`r=0.9306`) |
| `Entry A` 360p raw / `+1 px` aligned | `67.50` | `11.82` / **`7.71`** | `58.56` | `11.58` / **`7.62`** |
| `Exit A` 360p raw / aligned | `82.80` | `23.98` (`Δz=+63.3 mm`) | `95.81` | `11.20` / **`7.43`** (`−1 px`) |
| `Entry B` 360p raw / `+1 px` aligned | `70.67` | `22.47` (`Δz=−15.3 mm`) | `34.08` | `15.58` / **`9.68`** |
| **`Exit B` (`Δz = 0.0 mm`, raw pass)** | `115.69` | **`7.06` (PASS)** | `123.70` | **`6.73` (PASS)** |

**Lighting continuity is verified solved on both stations; remaining unaligned pixel MAE in `score_transition_room.py` is strictly the geometric `Flush` / stock deck vertical camera step:**

- **All invariants passed on both final runs:** 4/4 native transfers with zero intervention/loading/fade; docking, reciprocal links and both exterior models (`0.0 m`, `4–5e-6 rad`) held through `58/58` (Den) and `53/53` (Eye) observations; orbit retained twice; dynamic Narion→Wolf (`0005E633`) and Narion→Alpha Centauri (`0005E60A`) corrections passed; intentional undocking succeeded; `endpointDetail.passed = true`; `floorCheck.passed = true` on both (`stock-relief`, max `6.1 mm` on Den; `level`, max `5.3 mm` on Eye); zero blank frames across `862` (Den) and `883` (Eye) frames; full film and renderer coverage (`clips.A/B.covered = true`, `renderer_state.py` exit `0` over `11,171` and `9,976` samples, `entry_exposure.py` exit `0`, all 4 temporary MO2/save directories removed).
- **Renderer invariance confirmed:** `renderer_state.py` verified 12/12 invariant `SPerSceneConstants` groups unchanged across `The Eye` (`A` & `B`) and `The Den` (`B`), including `tonemap`, `hdrComposite`, `ibl`, `probeExposure`, `indirectHeader` (`bHasPrecomputedGI = 0`), `indirectTail`, `probeVolumeHeads`, `probeRenderTail`, and `volumetricApply`. `RoomContinuity.log` logged `exactMatch=1` VRAM slot reuse across all 4 handoffs on both runs (`slot=28` on Den, `slot=27` on Eye).
- **Why `visibility.json` still reports `passed: false` under `-ShipEdge Flush`:** `Flush` lowers Ship (`000830`) and Chamber (`0008B0`) floors by `−5.273 mm` to match Silent Runner's stock deck without altering Station (`Kit B`). Consequently `Exit B` (`Chamber −5.273 mm → Ship −5.273 mm`) has `Δz = 0.000 mm` and passes raw at **`7.06`** (Den) and **`6.73`** (Eye), whereas `Entry A` (`0.0 → −5.3 mm`), Eye `Exit A` / `Entry B` (`±5.3 mm`), and Den `Exit A` / `Entry B` (`+63.3 mm` stock cable cover / `−15.3 mm` stock flat deck) introduce genuine vertical camera shifts (`+2.00..+5.75 px` at 1080p for `−5.3 mm`; `+5.75..+17.50 px` for `−15.3 mm`, scaling linearly by `2.9×` with depth). Comparing `walk-A-room.png` and `walk-B-room.png` against themselves shifted by `−2.50 px` yields a zero-lighting-difference floor of `9.94` (`r = 0.8959`) and `12.78` (`r = 0.8480`) — proving that the unaligned raw `11.99 / 15.87` is bounded by geometry, while uniform alignment brings every Eye screenshot and 360p handoff cleanly below `10` (`7.73 / 8.82`, `r = 0.9512 / 0.9306`; `7.62 / 7.43 / 9.68 / 6.73`). Keep `score_transition_room.py`, `deck_height.py` and `Flush` collision heights unchanged; bridging differing ship/station floor heights across arbitrary vessels remains separate geometry work.

### Bridging the ship-to-station floor step with a sloped transition floor (`-ShipEdge Sloped`)

To test whether eliminating the `±5.273 mm` vertical camera step on Silent Runner ↔ The Eye turns all six unmodified `score_transition_room.py` visual checks raw-green without touching `Flush`, `OSFDockedRoom.esm`, `OSFAirlockEnvelopeParity.esm`, `RoomContinuity.dll`, `RoomObserver.dll`, `score_transition_room.py` or `deck_height.py`, `ship_edge.py --edge Sloped` (`91842ad`) replaces only the single `hknpBoxShape` inside `Floor.nif` (`BKit_Floor04x04_01.nif`) with two static `hknpBoxShape` bodies in `hknpPhysicsSystemData::bodyCinfos` (SHA-256 `B7BA0506A2258E16613AF442B5B55401ED613B3F22906F207F8C69B96515CD3B`, keeping `OSFDockedRoom.esm` `397761C3...` and the visible `BSGeometry` unchanged):

- **Body 0 (entry ramp):** `0.810 m` tilted box (`0.381°` pitch) whose front convex hull starts at local `y = 0.000 m` flush with Silent Runner's stock floor (`STOCK_TOP = −5.273 mm`, zero vertical step lip) and climbs smoothly to stock `0.000 mm` at `y = 0.801 m`.
- **Body 1 (level plateau):** axis-aligned `0.000 mm` box spanning `y ∈ [0.790, 4.000 m]` (flat top starting at `y = 0.799 m`, overlapping the ramp join within `0.017 mm`), placing all four native `PositionPlayer` transfers (`s ≈ 1.22 m` and `2.74 m`) on the shared `0.000 mm` datum alongside The Eye's stock deck.

Run with `-Docked -Film -DockTarget TheEye -ShipEdge Sloped -AirlockEnvelopeParity -AirlockContinuity -TraceRenderState` pinning the `Sloped` `Floor.nif` alongside the identical `OSFDockedRoom.esm`, `OSFAirlockEnvelopeParity.esm`, `RoomObserver.dll`, `RoomRenderState.dll` and `RoomContinuity.dll` (`562afa0`).

Run `20270101-160830-443-DockedTransitionRoom` at `91842ad` achieved **`visibility.json` `"passed": true` on the unmodified scorer** — every visual, film, deck-height, docking, orbit, system-correction and cleanup assertion passed raw:

| Metric (0–255 grayscale, unchanged scorer) | Eye Flush (`025735-553`, `±5.3 mm`) | Eye Sloped (`160830-443`, `0.0 mm`) | Acceptance limit |
| --- | ---: | ---: | --- |
| `walk-A` 1080p raw MAE / correlation | `11.99` / `0.9036` | **`4.60`** / **`0.9916`** | `< 10` / `> 0.90` (**PASS**) |
| `walk-B` 1080p raw MAE / correlation | `15.87` / `0.9234` | **`3.68`** / **`0.9940`** | `< 10` / `> 0.90` (**PASS**) |
| `Entry A` 360p raw peak / held MAE | `11.58` / `15.70` | **`5.08`** / **`3.46`** | `< 10` (**PASS**) |
| `Exit A` 360p raw peak | `11.20` | **`5.10`** | `< 10` (**PASS**) |
| `Entry B` 360p raw peak / held MAE | `15.58` / `13.48` | **`4.29`** / **`2.65`** | `< 10` (**PASS**) |
| `Exit B` 360p raw peak | `6.73` | **`6.24`** | `< 10` (**PASS**) |
| All 4 `PositionPlayer` transfer heights | `−5.3, 0.0, −5.3, −5.3 mm` | **`0.0, 0.0, 0.0, 0.0 mm`** | `0.0 mm` step |
| `floorCheck` (`level`, raw range) | `5.3 mm` (`[−5.3, 0.0]`) | **`5.3 mm`** (`[−5.3, +0.2]`) | `< 10 mm` (**PASS**) |

- **Smooth ramp physics verified:** Walking outbound across the `0.381°` ramp kept upward excursion at `+0.2 mm` (eliminating the `+13.4 mm` vertical-step bounce seen on the unmodified `0 mm` edge); all four transfers held `0.0 mm` (`localPositionDeltaMm` `z = −0.1 mm` on Entry A, `0.0 mm` on Entry B); walking back into Silent Runner descended cleanly from `0.0 mm` (`y = +2.74 m`) to `−5.3 mm` (`y = −1.60 m`, flush onto Silent Runner's stock floor).
- **Entry brightness & regional parity (`entry-exposure.json`, exit `0`):** Entry A mean `−1.58` (held `−1.72`, `door −0.32`, `ceiling +3.77`, `vents −3.07 / −2.40`); Entry B mean `−1.32` (held `−1.54`, `ceiling +0.55`, `vents −0.98 / −1.49`, `door −1.45`, `99.0%` of pixels unchanged).
- **Invariants & coverage:** `985` recorded frames (`468 + 517`) with `0` blanks and full film coverage (`maxGapMs = 85.31 / 48.62 / 76.38 / 48.60 ms`, `covered = true`, `stable = true`); `58/58` docked observations matching stock (`0.0 m`, `4e-6 rad`), orbit retained twice, Narion corrected to Alpha Centauri (`0005E60A`), intentional undocking passed, `endpointDetail.passed = true`, `4/4` temporary directories removed. `RoomContinuity.log` logged `exactMatch=1` VRAM slot reuse (`slot=0`) on all four handoffs plus Eye baked-GI suppression (`hasGi=1`). In the auxiliary `renderer-state.json` diagnostic (`11,223` valid samples), Entry B passed full coverage (`51.2 ms` max gap) while Entry A's crossing window had one `101.36 ms` renderer-view gap (`1.36 ms` over the `100 ms` diagnostic threshold during the `82.09 ms` `PositionPlayer` call), so `renderer_state.py` exited `2`.
- **Remaining scope limits:** `Sloped` is proven for Silent Runner ↔ The Eye (`5.273 mm` offset). Bridging The Den's `+10 mm` flat deck and `+58.9 mm` stock cable cover (`00187490`) or generalizing dynamic ramp pitch across arbitrary docked ships/stations remains separate work.

### Verifying `Sloped` ship-side repeatability (`-ShipDeck`) and `Set-DockApproach` datum behavior

Repeat the silent-runner `-ShipDeck` survey (`-Docked -DockTarget TheDen -DeckProfile -WalkDeck -ShipDeck -ShipEdge Sloped`) pinning `Sloped` `OSFDockedRoom.esm` (`397761C3...`), `Floor.nif` (`B7BA0506...`) and the survey `RoomObserver.dll` (`76F1B1FD...`).

- **Completed survey `20270101-171430-603-ShipDeckProfile`:** `0/5` mounted walks rose (`151` samples across walks 6–10, all `0.000 mm` min/max); `16/16` settled positions matched within `0.0 mm` XY; all 11 drops followed the analytical `0.381°` ramp linearly from `−5.273 mm` at local `Y = 0.00 m` to `−1.997 mm` at `+0.50 m` (repeat at `+0.1765 m`: `−4.146 mm` vs `−4.146 mm`); `105/105` observations between ship checkpoints kept docking, links, orbit and both exterior models; `4/4` temporary directories removed.
- **Root cause of the `5.273 mm` Silent Runner offset (`−0.926900` vs `−0.932173`):** Static RE (`OSF RE` `gameplay.actor_transforms` at `e41467d`, Steam `1.16.244.0` / Address Library v21) plus `deckWalk=3..4` of `171430-603` and failed attempt `20270101-171048-397-ShipDeckProfile` (where the first `Set-DockApproach` settled at `−0.932173` and the second hovered at `−0.926900`, tripping the `1 mm` datum-match check; excluded attempt `20270101-170620-084` lost focus after mounted walk 7, with walks 6–7 both at `0.000 mm`) proved that Silent Runner's `SMOD_Hab_Hope_Spine_A_INT` (`001E0501`) floor is a single flat `hknpCompressedMeshShape` plane at world `z = −0.932173 m`. `Set-DockApproach`'s shallow `+16.2 mm` drop (`port.z + 0.1 = −0.916 m`) non-deterministically settles `hknpCharacterProxy` (`ID 160918` / `161860`) supported `+5.273 mm` high at `−0.926900 m` while 3rd-person `BGSFootIk` (`ID 104437` / `104445`) masks it down to `−0.932173 m` until `Game.ForceFirstPerson` disables 3P FootIK and snaps player Z upward `+5.273 mm`. Deeper drops (`+205 mm`) and `ActorFallToGround` (`ID 101338`) settle cleanly onto `−0.932173 m`. For future production integration (where players walk in on the true `−0.932173 m` deck without `Set-DockApproach`), placing the chamber's `0x1E0501` lining at `+1.1663 m` above the true deck (instead of `+1.1609 m` calibrated against `−0.926900 m`) eliminates both the `5.273 mm` floor mismatch and the `5.4 mm` lining step without needing a ramp.

### Third station & star system generalization: Trident Luxury Lines Staryard (Cheyenne)

`Docked.ps1` and `Test-TransitionRoom.ps1` now accept `-DockTarget Trident` (`003120D5`, interior `00214667` `ssSettleTridentStaryard`, horizontal door `00223329` base `00169FAB`, flat `z = 2.500 m` corridor with 9 reflection probes and 10 local `8k` spotlights in Cheyenne `0005E607`). Run with the exact Eye full-pass `Sloped` + `AirlockEnvelopeParity` + `RoomContinuity` (`562afa0`) + `RoomRenderState` binaries and unmodified `score_transition_room.py` / `deck_height.py` / `renderer_state.py` / `entry_exposure.py`.

- **Clean single-run full raw pass `20270101-180730-388-DockedTransitionRoom` (`visibility.json` `"passed": true`, `score_transition_room.py` exit `0`, `entry_exposure.py` exit `0`, `renderer_state.py` exit `0`; zero ESM/DLL/scorer changes):**
  - **All six raw visual checks passed:** `walk-A` **`6.11`** (`r = 0.9836`, `matched = true`), `walk-B` **`3.31`** (`r = 0.9927`, `matched = true`), `Entry A` **`5.65`** (`maxGapMs = 84.80 ms`), `Exit A` **`4.98`** (`65.10 ms`), `Entry B` **`4.58`** (`91.85 ms`), `Exit B` **`5.79`** (`70.73 ms`); `0` blanks across `919` frames (`467 + 452`), `covered = true`, `stable = true`.
  - **Entry brightness & renderer parity:** `entry-exposure.json` exit `0` (`Entry A mean −0.92`, held `−0.26`, `heldVsRoom = 3.37`, `door +0.49`, `vents −2.42 / −1.16`, `ceiling +6.32`; `Entry B mean −0.85`, held `−1.32`, `heldVsRoom = 3.70`, `ceiling +1.47`, `vents −0.82 / −0.97`, `door −1.34`). `renderer-state.json` exit `0` (`10,189` valid samples, `covered = true`, max crossing gaps `96.13 / 93.43 ms`, `11/12` unchanged state groups). `RoomContinuity` automatically muted 12 foreign Trident lights, isolated host `ReflectionProbe` (`001AFAB5`) and `DiffuseProbe` (`002A2A19`), reused converged VRAM `slot=0` (`exactMatch=1`) across all four handoffs, and filtered a `2984.2`-lumen stale exterior light on return.
  - **Deck height & docking invariants:** `floorCheck.passed = true` (`level`, `maxObservedErrorMm = 5.3 mm`, all 4 transfers `0.0, 0.0, 0.0, 0.0 mm`, raw `[−5.3, +0.9] mm`); `54/54` docked observations (`0.0 m`, `9e-6 rad`), `matchesStock = true`, `originalDoorsLinked = true`, `exteriorsLoaded = true`, `attachedInRoom = [true, true]`, **`dock.system = corrected` (`Narion 0005E630 → Cheyenne 0005E607`)**, intentional undocking passed, `endpointDetail = true`, `4/4` temporary directories removed.
  - (Earlier complete attempt `20270101-175529-383` passed every visual/stability/dock/deck check — `walk-A 5.13` / `r=0.9895`, `walk-B 3.20` / `r=0.9935`, handoffs `4.90 / 5.32 / 5.58 / 6.05`, `floorCheck 5.3 mm`, `50/50` docked — missing `covered` by `1.34 ms` on Entry B's `101.34 ms` WGC gap; excluded WGC recorder exit-crash attempts `173232-635`, `174119-290` and `180018-215` all removed `4/4` temporary directories.)
- **True-deck mounting control `20270101-172327-176-DockedTransitionRoom` (`stock-ship` landed on Silent Runner's true deck `−0.932173 m`):**
  - **`floorCheck` `passed: true` (`level`, `rawMm = [0.0, 0.0]`, `maxObservedErrorMm = 0 mm`)**, `walk-B` **`3.20`** (`r = 0.9932`), `Exit A` **`4.96`**, `Entry B` **`4.86`**, `renderer_state.py` exit `0` (`90.00 / 90.42 ms`), `entry_exposure.py` exit `0` (`Entry B` regional held deltas `−0.33` to `−1.41`, `Entry A mean −0.94`), `54/54` docked (`Narion → Cheyenne` corrected), `4/4` temp dirs removed. Only ship-side visual checks shifted (`walk-A = 11.38`, `Entry A = 10.36`, `Exit B = 14.83`, `−3 px` shift) because mounting `Kit A` at `−0.932173 m` exposed the `5.4 mm` vertical offset between Silent Runner's stock `0x1E0501` hull (`+1.1663 m` above `−0.932173`) and `OSFDockedRoom.esm`'s `+1.1609 m` chamber lining — directly confirming the `+1.1663 m` lining height needed for future production integration.

### Zero-step true-deck alignment without custom collision (`-ShipEdge TrueDeck -AirlockTrueDeckParity`)

Eliminating the `Set-DockApproach` `+5.273 mm` hover (`port.z + 0.30` deterministic drop onto Silent Runner's true physical floor `−0.932173 m`), mounting **100% unmodified stock `BKit_Floor04x04_01.nif`** (`ship_edge.py --edge TrueDeck`, SHA-256 `76E1D3986F976F34F0AC4C3B14A51C8AA6EF197266FC4B2EAC9A8FD449CB003F`, `OSFDockedRoom.esm` `397761C3...` unchanged), and setting the `0x1E0501` lining references (`000874` Kit B, `000823` Chamber) to Silent Runner's exact true-deck offset `+1.166318 m` (`chamber_lights.py --true-deck-parity`, `OSFAirlockTrueDeckParity.esm` SHA-256 `083594CD937163282C536200CD8D11F2496051890656D19F63E79BDB8241DFB7`) eliminates the `5.273 mm` step, removes the custom two-body ramp mesh, and passes all unmodified scorers raw at `0.0 mm` error on both The Eye and Trident Staryard:

- **Ship-side repeatability survey `20270101-182254-332-ShipDeckProfile` (`-ShipDeck -ShipEdge TrueDeck`):** `0/5` mounted walks rose (`208/208` samples across mounted walks 6–10 at exact `0.000 mm` min/max); `16/16` settled positions matched within `0.0 mm` XY with `0.000–0.002 mm` vertical delta across the entire seam on stock `BKit_Floor04x04_01.nif`; `4/4` temporary directories removed.
- **Full raw filmed passes with identical pinned `RoomObserver.dll` (`3B2E5233...`), `RoomContinuity.dll` (`562afa0`), `RoomRenderState.dll`, and unmodified `score_transition_room.py` / `entry_exposure.py` / `renderer_state.py`:**

| Metric (unmodified scorers) | The Eye `TrueDeck` (`20270101-183049-610`) | Trident `TrueDeck` (`20270101-183436-433`) | Limit |
| --- | ---: | ---: | --- |
| `SCORE / EXPOSURE / RENDER` exits | **`0 / 0 / 0`** | **`0 / 0 / 0`** | `0 / 0 / 0` |
| `floorCheck` (`level`, `rawMm`, `maxError`) | **`[0.0, 0.0]`, `0 mm`** | **`[0.0, 0.0]`, `0 mm`** | `< 10 mm` |
| All 4 `PositionPlayer` heights | **`0.0, 0.0, 0.0, 0.0 mm`** | **`0.0, 0.0, 0.0, 0.0 mm`** | `0.0 mm` |
| `walk-A` 1080p raw MAE / `r` | **`4.58`** / **`0.9919`** | **`5.02`** / **`0.9899`** | `< 10` / `> 0.90` |
| `walk-B` 1080p raw MAE / `r` | **`3.51`** / **`0.9945`** | **`3.19`** / **`0.9931`** | `< 10` / `> 0.90` |
| 360p handoffs (`EnA / ExA / EnB / ExB`) | **`5.10 / 4.47 / 5.08 / 6.43`** | **`4.82 / 4.67 / 4.65 / 6.41`** | `< 10` |
| `Entry A` held MAE / `heldVsRoom` / mean | **`3.32`** / **`3.72`** / `−1.63` | **`3.46`** / **`3.53`** / `−0.31` | — |
| `Entry B` held MAE / `heldVsRoom` / mean | **`2.59`** / **`4.16`** / `−1.49` | **`2.86`** / **`3.52`** / `−1.64` | — |
| Renderer samples / gaps (`A / B`) / invariant | `10,400` / **`95.36 / 47.26 ms`** / `11/12` | `10,415` / **`88.93 / 89.85 ms`** / **`12/12`** | `< 100 ms` |
| Film frames / blanks / `covered` | `958` (`467+491`) / `0` / `true` | `920` (`447+473`) / `0` / `true` | `0` blanks |
| Dock samples / system correction / cleanup | `54/54` / `Narion → Alpha Centauri` / `4/4` | `53/53` / `Narion → Cheyenne` / `4/4` | All pass |

  (Excluded incomplete Eye attempt `20270101-182727-872` hit the intermittent WGC recorder exit failure closing `crossing-A`, cleaned `4/4` temporary directories, and independently reproduced `walk-A = 4.67`, `r = 0.9919`, `0.001 mm` floor height.)

### Companion traversal cell-lock deadlock fix (`-WithCompanion`, `RoomCompanion.dll`)

Bethesda's native `transitionCell` reference-transfer path deadlocks whenever any non-player actor (e.g. active companion Sarah Morgan `00005986`, base `00005983`) qualifies for transfer: `TESObjectCELL::ForEachReference` (`ID 63054`, `0x140B1E190`) acquires the cell READ lock (`cell + 0x118`) across both `61385+0x76A` (chamber exit/projection) and `61402+0x547` (close-finish entry), and visitors `61386+0x4E` / `61439+0x50` (the only two direct callers of `MoveRefAcrossTransition` `ID 61382`, `0x140A89D60`, in `Starfield.exe 1.16.244.0`) call `61382 → 63383 → 63034 → 62697` inline while the same thread holds that read lock, requesting a write lock on the same `cell + 0x118`.

- **Private fix `RoomCompanion.dll`** (`tools/airlock-proof/observer/RoomCompanion.cpp`, target `RoomCompanion` in `xmake.lua`, `OSF RE` `world.seamless_transitions_core`): hooks both `ForEachReference` call sites (`61385+0x76A`, `61402+0x547`) to install a thread-local RAII pending queue, and both `61382` call sites (`61386+0x4E`, `61439+0x50`) to capture `(NiMatrix3, NiPointer<fromDoor>, NiPointer<toDoor>, NiPointer<ref>)` by value instead of calling `61382` inline. Immediately after `63054` returns and releases `cell + 0x118`, the scope re-validates each queued ref and executes the original `61382` transfer outside the read lock. Solo `RoomObserver` controls remain untouched (pinned `ship-edge/*/RoomObserver.dll` unchanged; survey/companion `build/airlock-proof/RoomObserver.dll` delegates `FormType::kACHR` in `RoomTransfer` only when `RoomCompanion.dll` is loaded while still holding static lining `000823` and failing any unexpected non-actor candidate).
- **Verified full 4-leg live filmed pass with active Sarah Morgan on The Eye (`20270101-184834-174-DockedTransitionRoom`, `-Docked -Film -DockTarget TheEye -ShipEdge TrueDeck -AirlockTrueDeckParity -AirlockContinuity -WithCompanion -TraceRenderState`):**
  - **All 4 companion transfers succeeded natively in 1–2 ms each with zero deadlock (`RoomCompanion.log`):**
    1. `visitor=61439` (`FF01BE85 → 04000802`, `after=04000802`, `pos=(0.409, -1.100, 0.001)`, `2 ms`)
    2. `visitor=61386` (`04000802 → 0001285B`, `after=0001285B`, `pos=(0.409, -41.144, 2.000)`, `1 ms`)
    3. `visitor=61439` (`0001285B → 04000802`, `after=04000802`, `pos=(0.409, 1.100, 0.000)`, `1 ms`)
    4. `visitor=61386` (`04000802 → FF01BE85`, `after=FF01BE85`, `pos=(-3.591, 27.325, -0.932)`, `1 ms`)
  - **All unmodified visual, exposure, renderer, deck, docking and cleanup checks passed raw:** `SCORE_EXIT=0` (`visibility.json` `"passed": true`, `walk-A = 4.33` / `r = 0.9936`, `walk-B = 3.80` / `r = 0.9944`, 360p handoffs `4.91 / 4.81 / 4.12 / 5.96`, `1,130` frames, `0` blanks, `covered = true`, `stable = true`), `EXPOSURE_EXIT=0` (`Entry A held 3.12 / heldVsRoom 3.70`, `Entry B held 2.92 / heldVsRoom 3.08`, `localPositionDeltaMm = 0.0`), `RENDER_EXIT=0` (`9,608` samples, `covered = true`, gaps `98.16 / 42.66 ms`, `12/12` & `11/12` invariant groups), `floorCheck = level` (`rawMm = [0.0, 0.0]`, `maxObservedErrorMm = 0 mm`), `56/56` docked (`0.0 m`, `4e-6 rad`, `Narion → Alpha Centauri` corrected, intentional undock passed), `0` prevented moves, `4/4` temporary directories removed. (Initial trial `20270101-184358-467` also completed without deadlock and proved legs 1–2 before Sarah's unrestrained AI walked out of the return threshold box during the pre-close screenshot pause.)

### Orthogonal ports (`yaw = π`), second ship hull (`Stronghold` `0005E82F`) and multi-round endurance

Added opt-in `-DockTarget TheClinic` (`001DE8BE` / `001DEBE6`, horizontal door `001DE8C2`, `yaw = π` orthogonal E/W, Narion `0005E630`), `-HomeShip Stronghold` (`00055FC2`, side `ExSm` docker `0005E82F`, `yaw = π` / `0.0`, `ShipCrossPassMid` corridor) / `Marathon` (`00055FBF`), and `-Rounds <1..5>` to `Docked.ps1` and `Test-TransitionRoom.ps1` while preserving all 1-round scorers unchanged:

- **Orthogonal E/W station port — The Clinic (`20270101-185626-168-DockedTransitionRoom`, filmed `TrueDeck` + `RoomContinuity` + `RoomRenderState`):**
  - All 4 native transfers, rotated Kit B (`yaw = +π/2`) and `RoomContinuity` rotated OBB light/probe isolation (`2` foreign lights, `ReflectionProbe 0016712B`, `DiffuseProbe 003E610A`, `slot=25` `exactMatch=1` across all 4 handoffs, `15,915.5`-lumen stale exterior light filtered), `floorCheck = level` (`[0.0, 5.0] mm`, matching The Clinic's `+5 mm`, most likely its floor plates with a collision top of 4.85 mm, as the `SettleEleosRetreat_Floor05` tile has no collision), `58/58` docked (`0.0 m`, `6e-6 rad`), `endpointDetail = true`, intentional undock and `4/4` temp-dir cleanup all passed. (`dock.system = unexercised` as expected in Narion `0005E630`.)
  - **Engine finding on `±90°` rotated `transitionCell` transfers:** Lighting and all **`12/12` `SPerSceneConstants` groups** stayed completely invariant (`Entry A`: `walk-A = 4.80`, `r = 0.9907`, `Entry A = 4.58`; `Entry B` regional held deltas `ceiling −0.95`, `vents −2.05 / −0.55`, `door +0.47`), proving lighting continuity is yaw-independent. However, frame inspection (`diag_A_f387..389`, `diag_B_f190..194`) exposed a genuine `±90°` first-person camera/body turn swing (`Exit A` `0° → 90°` peak `47.87`, `Entry B` `270° → 180°` peak `42.42`, `walk-B = 21.08` with Frame-0 motion blur + `~0.4 s` lateral/yaw camera bounce) that does not occur on `0°` or `180°` transfers. Production integration must align chamber orientation or synchronously reset `NiCamera::previousWorld` and 1P turn-in-place state across non-zero yaw deltas.
- **Second home ship hull + different docker base — Stronghold at The Eye (`20270101-190025-152-DockedTransitionRoom`, unfilmed `TrueDeck` + `RoomContinuity`):**
  - `Stronghold` (`00055FC2`, port `0005E82F` `ExSm_Horiz`, orthogonal `yaw = 3.141593`, `ShipCrossPassMid` corridor) completed all 4 native transfers with **`floorCheck = level`, `rawMm = [0.0, 0.0]`, `maxObservedErrorMm = 0 mm`**, `51/51` docked (`0.0 m`, `5e-6 rad`), **`Narion → Alpha Centauri` corrected**, `walk-B = 3.64` (`r = 0.9943`), `endpointDetail = true`, intentional undock and `4/4` temp-dir cleanup. `walk-A` (`57.02`) showed the expected wall mismatch because `OSFDockedRoom.esm` leaves `Kit A` unlined (borrowing Silent Runner's HopeTech `0x1E0501`), confirming production must place a self-contained interior shell on both endpoint kits.
- **Multi-round-trip endurance (`-Rounds 2`, 8 consecutive native transfers on The Eye, zero `setpos` on Round 2):**
  - **Solo endurance (`20270101-191235-143-DockedTransitionRoom`):** **PASS** — `8/8` native transfers, **`min = 0.0 mm`, `max = 0.0 mm`** across all 8 transfers, zero visual degradation between Round 1 and Round 2 (`walk-A = 4.51` / `r = 0.9919`, `walk-B = 3.64` / `r = 0.9944`, `r2-walk-A = 4.54` / `r = 0.9919`, `r2-walk-B = 3.78` / `r = 0.9928`), **`8/8` exact VRAM slot reuse (`slot=3`, `exactMatch=1`)** with zero probe/light isolation leak, docking/orbit/exteriors preserved, intentional undock passed, `4/4` temp dirs removed.
  - **Companion endurance (`20270101-190745-221-DockedTransitionRoom`, `-Rounds 2 -WithCompanion`):** `8/8` player transfers and **`8/8` native companion Sarah transfers (`1–2 ms` each, zero deadlocks, zero `moveto` calls between any of the 8 transfers)**, **`8/8` exact VRAM slot reuse (`slot=19`, `exactMatch=1`)**, docking/orbit/exteriors/undock and `4/4` temp-dir cleanup passed (`r2-walk-B = 4.50`, `r = 0.9888`; a `−21.8 mm` player Z dip occurred on legs where Sarah's test-placed `0.38 m` cylinder brushed the player's `−0.17 m` shifted X). (Interrupted attempt `20270101-190416-569` caught the duplicate Round-2 capture filename before adding `r2-` prefixes and cleaned `4/4` temp dirs.)

### Vertical docking hatch feasibility (`-Vertical`, `Marathon` `00009CF4` ↔ `The Eye` `00169FAB`)

Investigated vertical docking hatches (`00009CF4` `ShipDockingHatchCeiling01` / `DockingHatchCeiling.nif` and `00205AA6` `ShipDockingHatchFloor` / `DockingHatchFloor.nif`) via static RE (`61401`, `61402`, `61383`, `61379`, `61389`), live survey of `Marathon` (`00055FBF`) docked to `The Eye` (`00012894`), and a private elevated vertical-to-horizontal L-chamber fixture (`tools/airlock-proof/vertical_room.py` → `build/airlock-proof/vertical/OSFDockedRoom.esm`, opt-in `-Vertical` in `Docked.ps1` / `Test-TransitionRoom.ps1` plus in-volume destination preloading in `RoomObserver.cpp`):

- **Live vertical-docker survey (`20270101-191653-735-DockedTransitionRoom`, `-Docked -Survey -HomeShip Marathon -DockTarget TheEye`):** Confirmed `Marathon` exposes reciprocal `XTEL` vertical ceiling hatch `00009CF4` at `(0.0, 11.638, −1.250), yaw = 0.0` paired with `The Eye` horizontal port `0016D4D2` (`00169FAB`), with identical `GalaxyCell`/`scTheEye` exterior ownership (`4/4` temp dirs removed).
- **AnimGraph `_Load.agx` auto-close discovery (`20270101-192823-539-DockedTransitionRoom`):** Activating unmodified `00009CF4` with `transitionCell` set cleanly invoked `HandleOpen (61401)` without a loading screen (`kClosed 3 → kOpening 2`), but its stock `BGSAnimationGraph_Component` (`SimpleOpenClose07_Load.agx`, shared by `00205AA6` and `00169FAB`) auto-closed `kOpening (2) → kClosing (4) → kClosed (3)` after `492 ms` without ever reaching `kOpen (1)`. Its animation folder already ships standard `open.af` / `close.af` clips compatible with `SimpleOpenClose01.agx`. Cloning `00009CF4` as `01000825` (`OSFVerticalDockingHatch`) with `ANAM = SimpleOpenClose01.agx` held `kOpen (1)` cleanly (`20270101-193353-432-DockedTransitionRoom`; also identified that `SHAFT_HEIGHT = +3.80 m` overlapped Marathon's upper ceiling/docker cap and setting `Y` before `Z` dropped the player down Marathon's floor ladder hole).
- **Full 4-leg vertical-to-horizontal L-chamber live PASS (`20270101-194149-729-DockedTransitionRoom`, `SHAFT_HEIGHT = +5.00 m`, `TransitionCellBound` at `(0,0,0)` half-extents `(1.4, 1.4, 2.0)`):**
  - All 4 native `PositionPlayer` transfers succeeded with zero loading screens, zero fades, zero prevented moves and sub-millimeter 3D transform accuracy (`RoomObserver.log`):
    1. `FF01C252` (Marathon) → `04000802` (Elevated L-chamber): `60.86 ms`, `z = 0.0000` (`x = 0.0000, y = 0.0000`)
    2. `04000802` → `0001285B` (The Eye): `27.31 ms`, `z = 0.0000` (`x = 0.0000, y = −2.0000`)
    3. `0001285B` → `04000802`: `14.40 ms`, `z = 0.0000` (`x = 0.0000, y = +0.7757`)
    4. `04000802` → `FF01C252` (Marathon elevated shaft): `20.26 ms`, **`z = +5.0000` local (`+3.750003` world, exact `0.003 mm`)**, `x = −0.7757, y = 4.6000`
  - Engine `61383` automatically linked both inner vertical hatch `RA` (`04000812`) and inner horizontal door `RB` (`04000813`, showing `THE EYE — BOARD [E]` in `vert-A-room.png`). Orbit retention, exterior retention, dynamic system correction (`Narion 0005E630 → Alpha Centauri 0005E60A`), intentional `InstantUndock` and `4/4` temporary-directory cleanup all passed.
  - **Production takeaway:** Native `transitionCell` handles vertical-to-horizontal L-chambers cleanly, while production must (1) redirect `SimpleOpenClose*_Load.agx → SimpleOpenClose01.agx` per-ref via `IAnimationGraphComponent::Instantiate` (`vtbl ID 393408` slot 0 / `ID 41167`), (2) suppress ship ceiling plug (`0030D5FD`) and upper docker hull cap collision/geometry along the shaft (`vert-A-threshold.png` / `vert-B-arrival.png`), and (3) integrate climbing through the hatch with existing `LadderHatch` / `LadderClimb`.

### Save / load & reset verification (`-SaveLoad`) and Production Integration Plan

Added opt-in `-SaveLoad` mode to `Test-TransitionRoom.ps1` and `Docked.ps1` using Papyrus `cgf "Game.RequestSave"` (isolated inside `OSFTestingFixture\<run-id>\`) and `load <saveStem>` with `TrueDeck` + `AirlockTrueDeckParity` + `RoomContinuity` + `RoomCompanion` on Silent Runner ↔ The Eye:

- **Initial diagnostic run `20270101-194904-537-DockedTransitionRoom`:** Caught two concrete engineering findings before fixing `RoomObserver.cpp`:
  1. `RoomObserver.cpp`'s Milestone 4 auto-preload had fired on horizontal exit arrival (`14:51:35.445`), prematurely pre-mounting Silent Runner (`FF01BA57`, `cells=10,10,6`) before saving. Scoped the auto-preload strictly to vertical shafts (`onShip && pos.z > 1.0f`).
  2. Fast same-cell reloads (`1.4 s`) pulse `Main::resetGame` between `BSService::TaskQueue` ticks, so polling `main->resetGame` in `RoomContinuity::TickMainThread` missed the reset pulse — confirming production must drive teardown/restoration via `SaveInternal`, `SaveLoadEvent`, `GameResetEvent`, and `TESLoadGameEvent`.
- **Clean full `-SaveLoad` PASS (`20270101-195328-504-DockedTransitionRoom`):**
  - **Endpoint save & reload (`Save1` inside The Eye `0001285B` with mounted airlock, `RoomContinuity` and `RoomCompanion`):** Reloading preserved `cell = 0001285B`, `docked = true`, `inSpace = true`, `owner = 00012894`, `partner = 00012894`, `galaxy = 00018343`, `attached = true`, `space = true`, both parent cells and both stock `XTEL` links (`0016D4D2 ↔ FF01C97F`). Vanilla Starfield streams the unoccupied vessel's exterior lazily on station reload (`home3D = false, station3D = true`).
  - **In-chamber save behavior (`04000802`):** Starfield refused one `Game.RequestSave` for a reason that is still unknown (its permission check has no rule for such cells) while standing inside the unowned `transitionCell` chamber (`chamberSaveBlocked`, zero `.sfs` written in 15 s).
  - **Post-reload return crossing & deliberate undock:** Reloading `Save1` a second time and walking back `The Eye → Chamber → Silent Runner` succeeded cleanly with `0` prevented moves, `4/4` native companion Sarah transfers (`1–2 ms` each across pre-save outbound and post-reload return), `RoomContinuity` re-isolation + exact VRAM slot reuse (`exactMatch = 1`), `Narion 0005E630 → Alpha Centauri 0005E60A` correction, `settled-ship` on true deck (`z = −0.932173 m`), automatic restoration of **`home3D = true` and `station3D = true`**, intentional `InstantUndock` clearing partner/links cleanly, and `4/4` temporary directories removed.
- **Production Integration Readiness Plan:** See [PRODUCTION_PLAN.md](PRODUCTION_PLAN.md) for the complete private engineering blueprint covering runtime multi-hull chamber authoring, `RoomContinuity` ↔ `VisualSnap`/`LightingBlend` coexistence, `±90°` rotated-port camera reset, `RoomCompanion` ↔ `CompanionArrival` integration, vertical docking hatches, `SaveInternal`/`SaveLoadEvent`/`GameResetEvent`/`TESLoadGameEvent` lifecycle, and phased rollout gates. Since 2027-01-02 its [Phase 2](PRODUCTION_PLAN.md#9-phase-2-as-built) is in `src/`, switched off and not yet run in the game.

## Reading the evidence

Read `[Dock] systemCapture` and `[Dock] systemCall` in `RoomObserver.log` alongside `dock.system` in `visibility.json`.

1. Both captures must name the same pair and give the system observed on station arrival at `102641+BBB`. Expect Alpha Centauri (`0005E60A`) for The Eye and Wolf (`0005E633`) for The Den. The observer passes that call through unchanged. Require two orbit retention messages and attachment in both chamber visits.
2. On the ship return, expect `102641+35E` to request Narion (`0005E630`). Only the current visit's validated system can replace that argument after checking the live pair, intended vessel and orbit again. There is no fixed fallback. The scorer compares the two legs offline. A different valid star could still reach the game, so stop on any disagreement.
3. Require `dock.system.status=corrected` for proof. A correct native return is `unexercised`. Missing observations, a rejected lookup or guard, and inconsistent evidence are reported separately. An early stop on the 35 cm positioning check says nothing about a later correction.
4. Check all four transfers, deck height, both exterior poses and models, the dock and both original links through the five-second hold. Inspect the two corridors and settled view, then verify that only the requested undock clears the partner and both links. Report exposure, blank frames and capture gaps separately even if the system test passes.

For future compatibility tests, compare the stock and mounted approaches in the same view before attributing a bump to the fixture. Keep lighting experiments separate. All five private-fixture milestones are complete; see [PRODUCTION_PLAN.md](PRODUCTION_PLAN.md) for production integration gates.
