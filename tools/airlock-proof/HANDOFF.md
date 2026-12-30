# Native airlock handoff after Stage 4

## Continue on another PC

Use the `dev` branches of [OSF Seamless Spaceships](https://github.com/ozooma10/OSF-Seamless-Spaceships/tree/dev) and [OSF RE](https://github.com/ozooma10/osf-re/tree/dev). The tested observer source is at `234b9d3`. The [engine evidence](https://github.com/ozooma10/osf-re/blob/722f8a72c5db0c50b8aefd634375077f8d3b3762/tools/ghidra/context_repo/modules/world.seamless_transitions_core.json) is at `722f8a7`. Read the [docked runbook](../../README.md#checking-a-docked-ship-and-station) and [observer](observer/RoomObserver.cpp).

The proof used Starfield Steam 1.16.244.0, Address Library v21 and recursive submodules CommonLibSF `f2d6ebb33` and commonlib-shared `42aa24353`. From a fresh mod checkout, rebuild the private payload with

```powershell
git submodule update --init --recursive
python -B tools/airlock-proof/transition_room.py --docked
xmake build -y RoomObserver
```

The docked ESM from the passing run had SHA-256 `430B452A49D7A30850DE3E7E1E926A67979531A00003B6DFE656440C1777142A`. DLLs, saves, logs and video are local to the test machine. Run IDs below identify observations on that PC.

For filming and scoring, the sibling folder `OSF Seamless` supplies `Film.ps1`, `flight.py` and `pictures.py` at [8ee7520](https://github.com/ozooma10/osf-seamless-transitions/tree/8ee7520). Install NumPy and Pillow for scoring. Live runs use the sibling [OSF Test Harness](https://github.com/ozooma10/testing-automation/tree/2555845) and its local queue, private fixture saves, Auto Load mod and built harness tools. Check that PC's setup before any requested live run. Keep this solo fixture out of normal profiles and saves.

## What worked

Returning from The Eye through the unowned chamber requested Narion instead of Alpha Centauri at `102641+35E → 97891`. The station exterior unloaded. Cleanup released the occupied marker at `64350+1AB` after the normal ship relink had succeeded. In the baseline this happened 209 ms after `PositionPlayer` returned, while both stock doors still pointed at each other.

Run `20261230-193118-753` preserved vessel placements, kept the galaxy attached during the chamber leg and supplied Alpha Centauri on the verified return to the Silent Runner. All 60 samples retained the dock and doors. Both exterior models stayed loaded and the two corridor views were correct. A deliberate `InstantUndock` released both links and the partner. Lighting continuity still failed. Suppressing the whole boarding call can leave only sky visible even with correct docking telemetry.

## Suggested next experiment

Keep the proven setup and change only how the observer obtains the system ID. The failed trial `20261230-193745-188` both removed `LeaveOrbit` and tried `RE::BSGalaxy::GetSystemFormID(partner->GetFormID())` on return. It logged no correction and lost the dock. That result does not isolate which change mattered.

Capture the system while the pair is still docked before entering the chamber. Compare it with the station arrival and the requested return system. Record which guard rejected a correction or whether the lookup failed. Revalidate the same live pair on exit and clear transient state on cancellation or reset. Keep stock camera setup, cleanup and intentional undocking intact. Prove this on The Eye before extending to a second station. Check the actual corridors alongside the logged dock, exterior positions, door links and deliberate release.
