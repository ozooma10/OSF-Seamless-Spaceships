# Docked `transitionCell` Airlock — Production Architecture & Integration Readiness Plan

> **Status on 2027-01-02:** Phase 1 and Phase 2 are in `src/`, behind `bDockedAirlock=0`. Phase 2 has passed the offline checks only. **None of the new code has run in the game.** [Phase 2 as built](#9-phase-2-as-built) says what was built, where it differs from the sections below, and what to test live first. Phases 3 and 4 are open. The live evidence in section 1 comes from the private fixture (`tools/airlock-proof/`, `build/airlock-proof/` and the private `xmake.lua` targets), which stays as it is.

---

## 1. Summary of Proven Private-Fixture Milestones (Steam `1.16.244.0` / Address Library v21)

All five reliability milestones have been verified against live Starfield `1.16.244.0` builds (`OSF Test Harness` isolated queue runs, unmodified visual/exposure/renderer/deck scorers, `66/66` offline Python unit tests):

| Milestone | Proven Capability | Verified Live Evidence |
| --- | --- | --- |
| **M1 — Zero-Step True Deck** | Stock unmodified `BKit_Floor04x04_01.nif` (`76E1D398...`), `0.0 mm` error, zero custom Havok collision | `-ShipDeck TrueDeck` `20270101-182254-332` (`0/5` rises, `0.000–0.002 mm`); The Eye `20270101-183049-610` (`0/0/0` exits, `0.0 mm`, `walk-A 4.58 / B 3.51`); Trident `20270101-183436-433` (`0/0/0` exits, `0.0 mm`, `walk-A 5.02 / B 3.19`, `12/12` `SPerSceneConstants` invariant) |
| **M2 — Companion Traversal** | `RoomCompanion.dll` defers `MoveRefAcrossTransition` (`ID 61382`) out of `TESObjectCELL::ForEachReference` (`ID 63054`) cell read lock (`cell + 0x118`) | The Eye `-WithCompanion` `20270101-184834-174` (`0/0/0` exits, active Sarah Morgan `00005986` transferred natively across all 4 legs in `1–2 ms`, `0.0 mm` deck, `walk-A 4.33 / B 3.80`, zero deadlocks) |
| **M3 — Generalization & Endurance** | Orthogonal E/W port (`The Clinic`, `yaw = π`), 2nd ship hull & docker base (`Stronghold` `0005E82F`), 2-round solo & companion endurance (`8` consecutive native transfers) | The Clinic `20270101-185626-168` (`12/12` invariant constants, exposed `±90°` 1P camera turn swing); Stronghold `20270101-190025-152` (`0.0 mm`, `Narion → Alpha Centauri`); Solo `-Rounds 2` `20270101-191235-143` (`8/8` transfers, `0.0 mm`, `8/8` VRAM `slot=3` reuse); Companion `-Rounds 2` `20270101-190745-221` (`8/8` player + `8/8` Sarah transfers, `1–2 ms`) |
| **M4 — Vertical Docking Hatches** | Vertical ceiling hatch (`00009CF4` `DockingHatchCeiling.nif`) ↔ horizontal station door (`00245B8E`) through elevated `+5.00 m` L-chamber | Survey `20270101-191653-735`; `_Load.agx` auto-close proof `20270101-192823-539`; `SimpleOpenClose01.agx` open-hold `20270101-193353-432`; full 4-leg round-trip PASS `20270101-194149-729` (`60.86 / 27.31 / 14.40 / 20.26 ms`, `0.003 mm` Z fidelity, `61383` linked both `RA` & `RB`, `Narion → Alpha Centauri`) |
| **M5 — Save / Load & Teardown** | `Game.RequestSave` + `load` with mounted airlock, `RoomContinuity`, and `RoomCompanion` | `20270101-195328-504`: endpoint save/reload preserved docking, orbit, parents, stock links, post-reload `RoomContinuity` re-isolation + VRAM reuse, post-reload return crossing (`The Eye → Chamber → Silent Runner` + Sarah), `home3D`/`station3D` restoration, and intentional `InstantUndock`. Native `Game.RequestSave` was refused inside unowned chamber `04000802`. |

---

## 2. Dynamic Runtime Airlock Chamber & Multi-Hull Strategy

The private fixture proved the mechanics with a static ESM (`OSFDockedRoom.esm`) calibrated to Silent Runner's HopeTech spine (`0x1E0501`). Production must generalize cleanly across **arbitrary player ships and stations**:

1. **Companion Lightweight ESM (`OSF Seamless Spaceships.esm`):**
   - Ships one reusable unowned interior `CELL` (`OSFDockedAirlockChamber`, `XCIM` fixed EV4 `0007CCC9`, `XEMP` `blackcube.dds`, zero ambient `XCLL`), one `TransitionCellBound` (`0009C014`) centered at `(0, 0, 0)` (note `ID 61389` tests chamber coordinates around `(0, 0, 0)` without subtracting the bound marker position), persistent endpoint kits (`Kit A`, `Kit B`), and self-contained airlock interior shells.
   - **Multi-Hull Self-Contained Lining (M3 Stronghold lesson):** Never rely on the host ship's hab corridor (`0x1E0501`) to line `Kit A`. Both `Kit A` and `Kit B` (and the Chamber) must supply identical modular airlock wall/ceiling/floor/trim geometry (`BKit_Floor04x04_01` or dedicated airlock tunnel mesh) so `Kit A` matches the Chamber regardless of ship manufacturer (HopeTech, Stroud, Deimos, Nova, Taiyo, modded hulls).
   - **Distinct Door Bases (`ID 61383` invariant):** `SetupTransitionLinks` (`ID 61383+0xEF / +0x107`) strictly requires the two endpoint doors to have **distinct `TESObjectDOOR` base FormIDs** matching the two unlinked inner doors inside the chamber. Author two distinct non-`_Load` `DOOR` bases (e.g. `OSFDockDoorShip` and `OSFDockDoorStation`, both bound to `SimpleOpenClose01.agx`), plus a third base (`OSFDockHatchVert`) for vertical L-chamber shafts.
2. **True-Deck Datum Placement & Stock Station Irregularities (M1 lesson):**
   - Never inject custom Havok ramp meshes. Mount `Kit A` directly at the ship's true physical deck height (measured via downward Havok raycast from the docking door approach, avoiding `Set-DockApproach`'s `+5.273 mm` `hknpCharacterProxy` hover; `OSF RE` `gameplay.actor_transforms`).
   - Mount `Kit B` flush with the station's physical deck height at the setback threshold. The Den has three cable covers (`0018748E`, `00187490`, `00187491`) that stand up to 48.9 mm above its deck within the length of the room. The room check refuses that, so it keeps the stock door.
   - **Setback vs. Replacement:** Evaluate replacing or visually shrouding the stock docking door (`00169FAB` / `0005E82F`) in place once the ship docks, rather than requiring 4.6 m of empty corridor behind every ship docker (compact Class-A ships may have `< 4.6 m` behind the docker). Keep the stock `XTEL` docking door intact (hidden/collision-suppressed while our airlock is mounted, never deleted or unlinked) so `IsSpaceshipDocked`, quest triggers, and `InstantUndock` remain 100% stock-compatible.

---

## 3. Visual Continuity Architecture (`RoomContinuity` + Existing `VisualSnap` / `LightingBlend`)

Production `OSF Seamless Spaceships` already runs `VisualSnap` (`src/VisualSnap.cpp`) and `LightingBlend` (`src/LightingBlend.cpp`) for landed bays. Docked `transitionCell` airlocks require **tight coordination** with those two modules so hooks never conflict:

1. **Dedicated `DockedAirlockContinuity` Subsystem** (porting the proven mechanisms of `tools/airlock-proof/observer/RoomContinuity.cpp`, gated strictly to active docked-airlock crossings):
   - **Non-destructive OBB isolation:** Rotate-aware OBB overlap test against `VolumeDB` (`ID 837389`) to temporarily mute overlapping foreign `BSLight`s (`ExtraLight+0x18`) and scale/drop overlapping foreign `BSReflectionProbe` (`ID 63500`) / `BSDiffuseProbe` (`ID 63503`) nodes while mounted — **zero `TESForm` mutation**, fully restored on unmount/save/reset.
   - **Exit IMGS + `PreExposure` Continuity:** Hooks on `102642+0x1F75`, `102642+0x1F88`, `62677+0x60` preserve the chamber's fixed EV4 `IMGS` across `GalaxyCell` transition frames until the endpoint `PostEffectVolume` owns the camera; copy `SceneDB` (`ID 837401`) live `PreExposure` synchronously across scenes and drive `bAlwaysInstantEyeAdapt` (`ID 933208`) during initial airlock volume entry.
   - **Frame-0 Zero-Dropout Reflection Probes & Lighting Isolation:**
     - Reorder `RenderSceneSubGraph` (`ID 834950` / `835180`) pass `[100] ReflectionProbe → [37]` (immediately after `[36] Lighting`) once at plugin load.
     - Hook `140411+0x1F72` (`PrepareReflectionProbe`), `+0x1F9B` (`AllocatePackedProbeBuffers`), `+0x2164` (`ProbePack`), `142258+0x1668` (`AllocOrFreeProbeVramSlot`) to suppress `forceResetFrame`, reuse the departing airlock probe's converged VRAM cubemap/SH slot (`exactMatch=1`), and capture all 6 faces on Frame 0.
     - Hook `140411+0x1DB0` (`PackSceneLight`) to filter transient Frame-0 non-EV-clamped `>500 lm` exterior space lights when exterior models remain loaded, and `140411+0x2C79` (`BuildIndirectHeader`) to suppress stale host baked GI grids (`hasGi=1`) inside the mounted airlock.
     - Hook `69262+{0x0A1, 0x2E3, 0x5F2}` (`Sky_UpdateGIFallbackCubemap`) to supply `Cell_ShipInteriorCube.dds` as shared Global IBL fallback inside mounted airlocks.
2. **Coexistence with `VisualSnap` & `LightingBlend`:**
   - During a docked `transitionCell` transfer, **suppress `VisualSnap::ArmOnArrival` and `LightingBlend::Start`** in `ShipTransitionController::HandlePositionPlayer`: both are designed for direct ship↔planet crossings and would overwrite `PreExposure` or re-trigger `bInstantEyeAdaptReset` (`ID 883702`) / color-grade blends, undoing the exact `12/12` `SPerSceneConstants` invariance achieved by `DockedAirlockContinuity`.
   - Keep `VisualSnap` and `LightingBlend` 100% unchanged for landed bays and ladder hatches.
3. **Fixing the `±90°` Rotated-Port 1P Camera Swing (M3 The Clinic finding):**
   - `20270101-185626-168` proved that lighting stays `12/12` invariant across `±90°` yaw deltas, while `PositionPlayer` induces a `~0.4 s` 1P camera/body turn-in-place swing + Frame-0 motion blur when chamber yaw differs from endpoint yaw by `±90°`.
   - **Two-layer fix for production:**
     1. Align the chamber's active door yaw dynamically (or choose the matching chamber orientation) when ship and station ports share an axis (`0°` / `180°`).
     2. For genuine `±90°` orthogonal pairs (e.g. Silent Runner N/S docked to The Clinic E/W), synchronously snap `NiCamera::previousWorld` (eliminating Frame-0 motion-vector blur) and zero the 1P turn-in-place yaw delta inside the `PositionPlayer` post-commit callback (`102642+0x1DB3` `PlayerUpdateCamera`). Validate with a filmed `-DockTarget TheClinic` regression check before shipping.

---

## 4. Companion Traversal Integration (`RoomCompanion` + `CompanionArrival`)

1. **Always-On Lock-Deferral Fix (`TransitionCellRefDeferral`):**
   - Port `tools/airlock-proof/observer/RoomCompanion.cpp` directly into production:
     - `61385+0x76A` and `61402+0x547` (`TESObjectCELL::ForEachReference`, `ID 63054`): thread-local RAII deferral queue.
     - `61386+0x4E` and `61439+0x50` (`MoveRefAcrossTransition`, `ID 61382`, the **only two** direct callers in `Starfield.exe 1.16.244.0`): capture `(NiMatrix3, NiPointer<fromDoor>, NiPointer<toDoor>, NiPointer<ref>)` and run `61382` immediately after `63054` releases `cell + 0x118`.
   - **Static Filtering (`BSXFlags::kDynamic` trap):** `61381` (`0x140A89C10`) selects both `FormType::kACHR` (`0x4B`) unconditionally and any non-actor static whose 3D `BSXFlags` has bit 6 (`0x40`) set (e.g. ship corridor modules like `001E0501`). Filter non-actor structural airlock statics at `61386+0x34` / `61439+0x33` so fixed airlock architecture never moves across cells while companions, followers, and legitimate dynamic items transfer natively in `1–2 ms`.
2. **Interplay with Existing `CompanionArrival` (`src/CompanionArrival.cpp`):**
   - When `CompanionArrival::Scope` wraps `PositionPlayer` during a docked `transitionCell` transfer, pass `walksThrough = false` (or skip `CollectFollowers` suppression for companions already transferred by `61382`), because `61382` natively preserves the companion's exact relative position inside the chamber without stacking them behind the player.
   - For companions who lag outside `TransitionCellBound` when the player closes the outer door, let vanilla `PlaceFollowersBehind` (or `CompanionArrival`'s delayed arrival) bring them into the destination endpoint once the player exits the chamber — never trap them in the unowned chamber.

---

## 5. Docking, Orbit & Dynamic Star-System Preservation

Port the generalized `Dock` + `Orbit` hooks from `tools/airlock-proof/observer/{RoomObserver.cpp,Dock.h,Orbit.h}` into `ShipSubSceneManager` / `ShipTransitionController`, strictly scoped to active docked-airlock crossings:

1. **Live Berth Discovery & Validation:** Discover the single reciprocal docked boarding door pair dynamically through `GetPlayerHomeShipSafe`, `GetDockedPartnerShipRef`, `GetShipOfCell`, and `ExtraTeleport::linkedDoor` — never hardcode FormIDs or fixed star systems.
2. **Dynamic Star-System Capture (`CaptureSystem`):** Before leaving either docked endpoint into the unowned chamber, resolve `BGSPlanet::GetCurrentBodyFormID()` → `BSGalaxy::GetSystemFormID(body)` and validate the `kSTDT` form.
3. **Three Scoped Hooks During Active Chamber Visits Only:**
   - `102642+0xD14` (`DockPlacement`): preserve the departing docked vessel's world position and transposed `EulerZXY` basis matrix when entering the unowned chamber (preventing the `−1.86e9 m` fallback displacement).
   - `102642+0x1234` (`LeaveOrbit`): retain the attached `GalaxyCell` orbit handle across the unowned chamber leg only while the docked pair and orbit remain valid.
   - `102641+0x35E` (`ChangeSystem`): on ship return from the unowned chamber, if the engine erroneously requests Narion (`0005E630`) instead of the captured live system, replace the argument with the validated captured system (re-checking `home`, `partner`, `IsSpaceshipDocked`, `OrbitAttached`, `home->parentCell`, and `!IsWorldGoingAway()`). Leave `102641+0xBBB` untouched.
4. **Early Skip & Deferred Havok Hygiene:** Reuse `ShipTransitionController`'s existing `GlobalSkipLoadingScreen` (`ID 883329`), `GlobalLoadingMenuSpinnerOnly` (`ID 883628`), and `GlobalAllowDeferredHavokAdd` (`ID 883688`) management on `61402+0x4E6` and `61390+0x1746` (`SwapTeleportRequest` `ID 102937`) so no black spinner frame appears while keeping Havok collision synchronous through placement.
5. **Preload Timing & `InstantUndock` Safety:**
   - Preload the destination vessel interior via `AttachSpaceshipInteriorCell` (`ID 57041`) only when the player enters the airlock heading inward (never on outbound arrival — M5 finding `20270101-194904-537`), and register it with `ShipSubSceneManager` so `OnPreSave` / `OnCellEvict` / `OnWorldTeardown` manage its lifetime.
   - Detect undocking (`!home->IsSpaceshipDocked()` or cleared stock `XTEL` links) and immediately unmount both kits and restore all isolated lights/probes before the ship separates.

---

## 6. Vertical Docking Hatch Integration (M4 Findings + Existing `LadderHatch` / `LadderClimb`)

M4 (`20270101-194149-729`) confirmed Starfield's native `transitionCell` pipeline (`61401`, `61402`, `61383`, `61379`, `61389`) supports full 3D transforms and vertical-to-horizontal L-chambers with zero horizontal restriction, while exposing three production requirements:

1. **AnimGraph `_Load.agx` Redirect:** Stock `00009CF4` (`ShipDockingHatchCeiling01`), `00205AA6` (`ShipDockingHatchFloor`), and `00169FAB` (`*_DockingDoor01_Load`) bind `SimpleOpenClose07_Load.agx`, which auto-closes `kOpening → kClosing → kClosed` after `~492 ms` without reaching `kOpen (1)` (`20270101-192823-539`). Reuse `OSF Seamless Spaceships`'s **already-installed** `IAnimationGraphComponent::Instantiate` hook (`vtbl ID 393408` slot 0 → `ID 41167`, `src/EngineBindings.h`) to redirect `SimpleOpenClose07_Load.agx → SimpleOpenClose01.agx` per-reference (or assign `SimpleOpenClose01.agx` on our cloned `OSFDockHatchVert` base).
2. **Ceiling Plug & Upper Docker Cap Suppression:** Suppress collision and visuals on the ship's ceiling plug (`0030D5FD` `ShpGenIntPerSm_HatchPlugCeiling`) and overhanging docker hull cap along the vertical shaft using `src/HatchChanges.cpp` (`HideRef` / `SuppressCollision` / `HideNode`) while the vertical airlock is active, restoring them cleanly on unmount/save/reset.
3. **Physical Ladder Climb Integration:** Combine `src/LadderHatch.cpp`, `src/LadderClimb.cpp`, and `src/HatchLid.cpp` with the elevated L-chamber so pressing `E` on a docked ceiling/floor hatch opens the lid, registers the traversal route up into the elevated `TransitionCellBound` shaft, and closes the hatch behind the player (or auto-triggers `HandleClose 61402` at the top of the climb) to seamlessly commit into the elevated L-chamber and walk horizontally into the station (and vice-versa on return). Floor hatches (`00205AA6`, `DoorIsFloorHatchKeyword`) mirror the exact same geometry with negative `SHAFT_HEIGHT` and `NVNM` clearance.

---

## 7. Save / Load, Refused Loads & World Reset Safety (M5 Findings)

Following `sfse-save-load-persistence` and live M5 verification (`20270101-194904-537` and `20270101-195328-504`):

1. **Event-Driven Lifecycle (Never Poll `main->resetGame`):**
   - Live run `194904-537` proved fast same-cell reloads pulse `Main::resetGame` between `BSService::TaskQueue` drain ticks, causing `RoomContinuity::TickMainThread` to miss the reset.
   - In production, drive all docked-airlock teardown and restoration from `ShipTransitionController`'s existing hooks:
     - **`Hooks::SaveInternal` (`BGSSaveLoadManager::SaveGame` `98622+0xCD → 98623`, covers both manual saves and Papyrus `Game.RequestSave`):**
       1. Restore all muted host lights, isolated reflection/diffuse probes, `bAlwaysInstantEyeAdapt`, probe INI overrides, and `ReflectionProbeSettingsDB` hysteresis.
       2. Unmount temporary runtime airlock refs back to their holding cells (or move them out of serialized ship/station cells) so **zero** transient airlock refs or modified lights/probes ever bake into the `.sfs` save file, AND detach any pre-mounted partner ship subscene via `ShipSubSceneManager::OnPreSave` (preventing pre-mounted subscene leaks across reload).
       3. Restore/re-mount lazily on the next post-save gameplay frame if the player is still docked in the same world.
     - **`SaveLoadEvent::kBegin` (requested load, which the game can still refuse):** Disarm all active handoff windows (`g_preserveExitImgsUntilMs`, `g_preserveProbesUntilMs`, `g_boarding`, `g_dockSystem`), restore continuity state and unmount, **but never while the player is in the chamber**: after a refused load the kits are their only way out. Guard `SaveLoadEvent::kFailed` (refused quickload) so surviving state reconciles cleanly without leaving lighting/probes stuck.
     - **`GameResetEvent` (Unity / New Game / Quit to Menu — may run off-thread):** Advance world generation counter atomically, clear all cached FormIDs/handles/VRAM slots without dereferencing retired engine pointers, restore globals/INIs safely.
     - **`TESLoadGameEvent` (completed load backstop):** Reconcile state and allow fresh berth discovery once the player's loaded cell attaches.
2. **In-Chamber Save Policy:**
   - Live run `195328-504` tried one `Game.RequestSave` in the chamber (`04000802`), 1.8 s after entry, and got no file. **That is not a native veto.** The game's permission check (`98657`) has nothing about unowned or transition cells, and what refused that one save is unknown.
   - So the mod refuses it: at `98622+0x83`, where the game asks before the save, and at the places that ask ahead (commit of autosaves and quicksaves, pause menu, quit, console). `SaveInternal` (`98622+0xCD`) is too late for a refusal, because the game has deleted the file to be replaced by then.
3. **Reloaded Station Exterior 3D (`home3D=false`):**
   - Live run `195328-504` confirmed reloading a save inside The Eye leaves `home3D=false` (vanilla lazy exterior streaming for the unoccupied vessel) while preserving `docked=true`, `inSpace=true`, `attached=true`, both `XTEL` links, and vessel parent cells; crossing back into Silent Runner restores `home3D=true` and `station3D=true` automatically. Production berth readiness checks must therefore require `IsSpaceshipDocked` + valid reciprocal `XTEL` links + `OrbitAttached` rather than prematurely rejecting a docked pair when the *unoccupied* vessel's exterior 3D has not streamed in yet.

---

## 8. Phased Production Rollout Plan & Regression Gate

When approved to begin production integration into `src/`:

| Phase | Scope | Verification Gate |
| --- | --- | --- |
| **Phase 1 — Companion Lock Deferral + Bindings** | Add `TransitionCellRefDeferral` (`61385+76A`, `61402+547`, `61386+4E`, `61439+50`) and new verified `IDs`/`Offsets` into `src/EngineBindings.h` (opt-in behind `bDockedAirlock` INI flag, default `0` until Phase 4). | `xmake build`, `xmake test`, `tools/audit-hygiene.py` (`0` errors). |
| **Phase 2 — Core Docked Airlock Mount + Orbit/System Preservation** | Ship `OSF Seamless Spaceships.esm` with self-contained airlock shells and distinct non-`_Load` doors; implement `DockedAirlockManager` (dynamic berth discovery, true-deck placement, `102642+D14`, `102642+1234`, `102641+35E`, `SaveInternal` / `SaveLoadEvent` / `GameResetEvent` / `TESLoadGameEvent` hygiene). | Unfilmed live round-trip + save/load + intentional undock across Silent Runner & Stronghold at The Eye, Trident, and The Den; `Test-BaySaves.ps1` regression clean. |
| **Phase 3 — `DockedAirlockContinuity` + `±90°` Camera Fix** | Port `RoomContinuity` into `src/DockedAirlockContinuity.cpp`, suppress `VisualSnap`/`LightingBlend` during docked-airlock legs, add `±90°` `NiCamera::previousWorld` + 1P turn-in-place reset. | Filmed visual + renderer parity gate (`MAE < 10`, `r > 0.90`, `0` blanks, `< 100 ms` gaps, `floorCheck < 10 mm`) across The Eye, Trident, The Clinic (`yaw = π`), and active companion. |
| **Phase 4 — Vertical Docked Hatches & Release Enablement** | Connect vertical ceiling/floor docking hatches (`00009CF4` / `00205AA6`) with `LadderHatch` / `LadderClimb` / `HatchChanges` + elevated L-chamber; expose `bDockedAirlock` in OSF Settings menu. | Live Marathon vertical-hatch round trip + multi-round endurance + landed bay/ladder regression suite + full hygiene & packaging audit. |

---

## 9. Phase 2 as built

**Parts.** `tools/authoring/build_airlock_plugin.py` writes the optional light plugin `OSF Seamless Spaceships.esm`: two holding cells with one kit each (nine refs), and the chamber. `build_airlock_liner.py` makes the lining that all three share. `src/DockedAirlockPolicy` has the layout, the room check and the decisions without any engine types. `src/AirlockRooms` moves the kits, `src/DockedCrossing` has the hooks around the move, and `src/DockedAirlock` runs it all. `tools/audit-hygiene.py` compares the plugin with the source.

**Different from the plan above:**

| Plan | Built | Why |
| --- | --- | --- |
| Both kits bring their own floor and ceiling | They stand on the deck of the vessel, and only the chamber has slabs | The first opening of an inner door makes the game add solid, invisible copies of the whole chamber behind it. The fixture's height results included those floors. The mod tells the game that the copies are there already, so the vessel's own deck is the only floor. |
| Hide or replace the stock door for short ships | The stock door stays as it is behind the far end | The kit ends 0.6 m from it. Ladders, side doors and furniture rule ships out, not the length of the hab. |
| Keep the departing vessel's own pose at `102642+D14` | The game places the ship next to the station, and only the station keeps its own pose | The ship's pose is out of date while the player is aboard, by up to 8 m in the fixture's logs and 352 m on a second boarding at The Den. |
| System from `GetCurrentBodyFormID` | `[[938414]+0x58]+0x50` | It is the value that the game compares with, and it stays valid in the chamber. |
| Unmount in `SaveInternal` | Unmount at `98622+0x83` by running the task queue on the spot | The file to be replaced still exists there, and the ship's list of refs is brought up to date before the save is written. |
| No unmount for the ship builder | Kits go home when `SpaceshipEditorMenu` opens | Confirming a changed ship deletes every ref in the old interior, including those of other plugins. |
| Any starstation with room | Not The Key either | Its hall never loads ahead, because of the scene on the first visit. So the airlock would only ever lead out of it. |
| A door waits for the vessel behind it | At the docking doors 1.5 s if that vessel does not load at all, 4 s after it was last seen loading, and never longer than 15 s. Then the kits go home for a minute. | In a fight, in a conversation and when memory is short nothing loads ahead. The stock door is behind the kit. |

**Not there yet.** Lighting and the camera turn at ports that lie across (Phase 3). Hatches in the ceiling or floor (Phase 4). Ship-to-ship docking. Turning back in the chamber, because the vessel behind has been unloaded.

**Known gap.** Loading a save from the chamber can delete the ship's kit together with the old interior of a player-built ship, if that save does not have this ship. There is then no airlock until the player has been back to the main menu, where the game loads all plugins again. Nothing else is lost, and no save is affected.

**Live checks, in this order.** Each one needs the user's go-ahead. Use the isolated queue, private saves and the real plugin and DLL.

1. Silent Runner at The Eye, rooms only: mount and stow 20 times. Compare 3D, collision and the place of every part with the plan, and check that the save afterwards has no change entry for them.
2. One round trip. Compare the ship's exterior pose with a stock boarding, and check the dock, both stock links, the star system and the deck height without the copied floors.
3. Every kind of save in the vessel, in a room and in the chamber, also with the console's `save`, then a load with everything, without the DLL and without the plugin. Compare the live value of `883601` with the thread that saves.
4. Undock, a failed quickload and a console `MoveTo` in the chamber, and a vessel that does not load ahead, as in a fight.
5. The ship builder at the station's technician, with a changed and an unchanged ship. Then load a save from before the change while the kits are out, and dock again.
6. A companion and crew in the room, the cockpit's own Board prompt, Stronghold, Trident and The Clinic. The Den has to keep its stock door.
7. `Test-BaySaves.ps1` and the landed bay and ladder routes, with the setting off.
