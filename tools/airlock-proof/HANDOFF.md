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

## Reading the evidence

Read `[Dock] systemCapture` and `[Dock] systemCall` in `RoomObserver.log` alongside `dock.system` in `visibility.json`.

1. Both captures must name the same pair and give the system observed on station arrival at `102641+BBB`. Expect Alpha Centauri (`0005E60A`) for The Eye and Wolf (`0005E633`) for The Den. The observer passes that call through unchanged. Require two orbit retention messages and attachment in both chamber visits.
2. On the ship return, expect `102641+35E` to request Narion (`0005E630`). Only the current visit's validated system can replace that argument after checking the live pair, intended vessel and orbit again. There is no fixed fallback. The scorer compares the two legs offline. A different valid star could still reach the game, so stop on any disagreement.
3. Require `dock.system.status=corrected` for proof. A correct native return is `unexercised`. Missing observations, a rejected lookup or guard, and inconsistent evidence are reported separately. An early stop on the 35 cm positioning check says nothing about a later correction.
4. Check all four transfers, deck height, both exterior poses and models, the dock and both original links through the five-second hold. Inspect the two corridors and settled view, then verify that only the requested undock clears the partner and both links. Report exposure, blank frames and capture gaps separately even if the system test passes.

Next compare the same stretch of The Den's deck (world x ≈ 46, y ≈ 42.2 to 41.5) during stock travel and with the passage mounted. Identify where the player rises before changing any geometry. Keep lighting experiments separate. Vertical docking and other ship layouts remain untested.
