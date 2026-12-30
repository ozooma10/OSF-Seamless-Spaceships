# Native airlock handoff for Stage 5

## Continue on another PC

Use the `dev` branches of [OSF Seamless Spaceships](https://github.com/ozooma10/OSF-Seamless-Spaceships/tree/dev) and [OSF RE](https://github.com/ozooma10/osf-re/tree/dev). The tested observer source is at `234b9d3`. The [engine evidence](https://github.com/ozooma10/osf-re/blob/722f8a72c5db0c50b8aefd634375077f8d3b3762/tools/ghidra/context_repo/modules/world.seamless_transitions_core.json) is at `722f8a7`. Read the [docked runbook](../../README.md#checking-a-docked-ship-and-station) and [observer](observer/RoomObserver.cpp).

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

## First Stage 5 experiment awaiting a live run

Keep the proven setup and change only how the observer obtains the system ID. The failed trial `20261230-193745-188` both removed `LeaveOrbit` and tried `RE::BSGalaxy::GetSystemFormID(partner->GetFormID())` on return. It logged no correction and lost the dock. That result does not isolate which change mattered.

Repeat `-Docked -Film` on the Silent Runner and The Eye. Keep the same ESM, direct boarding controls, ship loader, placement, `LeaveOrbit`, camera setup and intentional undock. The candidate at `66f98d0` calls `BGSPlanet::GetCurrentBodyFormID()` and then `BSGalaxy::GetSystemFormID(body)` immediately before each native entry. It checks that the result names a star. This lookup sequence exists in the installed game, but its result at a docked endpoint needs live proof.

Read `[Dock] systemCapture` and `[Dock] systemCall` in `RoomObserver.log` alongside `dock.system` in `visibility.json`.

1. Both captures must name the same pair and give the system observed on station arrival at `102641+BBB`. Expect Alpha Centauri (`0005E60A`) here. The observer passes that call through unchanged. Require two orbit retention messages and attachment in both chamber visits.
2. On the ship return, expect `102641+35E` to request Narion (`0005E630`). Only the current visit's validated system can replace that argument after checking the live pair, intended vessel and orbit again. There is no fixed fallback. The scorer compares the two legs offline. A different valid star could still reach the game, so stop on any disagreement.
3. Require `dock.system.status=corrected` for proof. A correct native return is `unexercised`. Missing observations, a rejected lookup or guard, and inconsistent evidence are reported separately. An early stop on the 35 cm positioning check says nothing about a later correction.
4. Check all four transfers, deck height, both exterior poses and models, the dock and both original links through the five-second hold. Inspect the two corridors and settled view, then verify that only the requested undock clears the partner and both links. Report exposure, blank frames and capture gaps separately even if the system test passes.

If this works, replace The Eye's fixed partner, interior and orbit checks with the live pair and stock parents in a separate trial on the same route. Then vary the station and system. Keep changes to lighting and port geometry in later runs.
