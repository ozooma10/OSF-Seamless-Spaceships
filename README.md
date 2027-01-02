# OSF Seamless Spaceships

lets you board and leave ships without a loading screen.

## When a landed ship loads

Within 12 m of your home ship's entrance, the mod checks your movement about ten times a second. Two consecutive steps must head toward the door or hatch on a path that passes within 2 m of it. You can look around while walking. Standing within 1 m of the entrance also counts. Using the door or hatch works even if the mod missed your approach.

If the ship is still loading when you use the door or hatch, that opens by itself once the ship is there, or after 15 seconds at the latest, in case the ship never loads. Walk away before that and it stays shut. This mostly concerns very large ships: one with 130 modules and 63 habs took almost four seconds to load on a fast PC, which is longer than the walk to its door.

If you stand in the way of a walk-in bay's door while it swings open, it passes through you instead of pushing you. You still cross at the threshold. If you walk through before the door is all the way open, it finishes opening behind you.

While a walk-in bay is open, the prompt at the door on your side says "Close". There is none while you stand in the doorway, where the door stays open.

Once you're about 6 m away outside, the inner door or hatch closes. The mod keeps the interior loaded through the closing animation and for another 2.5 seconds in case you turn back. If you turn away from a closed door before boarding, the same 2.5 seconds run from your last approach. Docked ships keep their usual behavior, and so does the ramp where the airlock below isn't used.

Loaded ahead, a transition takes less than 30 ms. If one takes 250 ms or longer, the log gets an `[Arrival]` warning that says whether the ship was loaded ahead and what the game waited for. A long frame right after a transition gets a `SETTLED` warning. Release builds log both. The log is `Seamless Spaceships.log`, without OSF.

## Performance mode

`bPerformanceMode` (off by default, also in OSF Settings) keeps your own landed ship loaded and its bay open for less time:

- The ship starts to load when you use its door or hatch, not as you walk up to it. The door waits for it as described above, usually for about half a second.
- The door or hatch shuts one to four seconds after you are through, on either side, instead of once you have walked 6 m away outside or 30 m inside.
- The ship unloads as soon as the door has shut, without the 2.5 seconds for turning back. It stays a little longer for companions who are still on their way out.

Going straight to the cockpit, "Jump through" and doors that open without walk-through or climbing don't wait, so the game pauses for a moment there while the ship loads. Docked ships and stations load as they do without the setting. With the airlock below, the ship loads while the ramp comes up.

## Landing bays as airlocks

`bBayAirlock` (on by default, also in OSF Settings) keeps the ramp and the bay door or ladder hatch from being open together where the air outside is unsafe. It works on your own landed ship with these bays:

- **Walk-in:** Taiyo Ship Bed 200 and Stroud Stability Pro. Needs `bHorizontalBayWalkThrough`.
- **Ladder:** Nova NG-6, Deimos 120LD and Hope 4. Needs `bLadderHatchClimb`. "Jump through" at a closed hatch skips the airlock.

Then, where the air is unsafe:

- Going in, use the bay door or hatch as usual. The prompt says "Raising ramp" while the ramp comes up, then the door opens. If the ship is still loading, the door waits up to 15 seconds for it. It shuts behind you and the ramp goes down again.
- Going out, the ramp is already up when the door opens. It goes down once the door has shut behind you.
- If you change your mind, use the open door to shut it. At a ladder hatch E climbs, so use "Lower ramp" on R (the reload key) instead, or step back for three seconds. The ramp goes down once the door or hatch has shut.
- While you are in the bay, the bells of the game's own airlock doors ring as the ramp starts to come up, and as the door shuts before it goes down.

While the ramp is up on your way in, you and the companions in the bay count as inside one of the game's own airlocks (the `SQ_Airlock` quest and its `ENV_Actor_InAirlockInterior` keyword). The game and mods such as Suit Protocol then treat the bay as safe. On your way out you don't, because the ramp is about to open. That includes turning back at the open door, or coming back out before it has shut.

Companions who are on the ramp or below it while it moves come into the bay, and everyone who follows you stands still in there until it has stopped. On your way out the ramp stays up until your companions have followed you.

The bay works as it does without the setting in a fight, on worlds with safe air and when anybody else stands on the ramp. If they step on it while it comes up, it goes back down and the door opens without the airlock. Before it comes down it waits up to three seconds for them to walk out from below it. If the ramp doesn't move, the door opens anyway. Saving, loading and fast travel put the ramp down at once.

## An airlock between a docked ship and a starstation

**Not tested in the game yet.** `bDockedAirlock` (off by default, only in the INI) puts a short airlock behind the docking doors of your ship and the starstation it is docked to. It needs `bDockedShipTransitions=1` and the optional plugin `OSF Seamless Spaceships.esm`. Everything else in the mod works without that plugin. Starfield turns achievements off while such a plugin is active.

- Open the airlock's door, walk in and use the door again. It shuts behind you, and the door ahead leads to the other side. You can't turn back in between, unless the ship has undocked.
- There has to be room for it: about 5 m of level floor behind both docking doors, with no ladder, hatch or side door there. Docking hatches in the ceiling or the floor don't have one yet. Where there is no room, the docking door works as it does without the setting, and the log says why. The Den is such a place, because of the cables on its floor. The Key has none either, because the mod never loads it ahead.
- It appears while you look elsewhere or are farther away, once both sides have loaded.
- If the other side doesn't load, as in a fight, the airlock goes away after a moment and you use the docking door behind it.
- You can't save between the two doors. Everywhere else the airlock goes away for the moment in which the game saves. So a save never has it, and also loads without the mod or the plugin.
- After you load a save inside a station, it comes back once you have been aboard your ship.

`tools/authoring/build_airlock_plugin.py` makes the plugin and `build_airlock_liner.py` the model in it. `tools/audit-hygiene.py` checks that both still match the source. The [production plan](tools/airlock-proof/PRODUCTION_PLAN.md) says what is still to come.

## Languages

With OSF Settings installed, the mod follows the game's language (`sLanguage`). It has English, German, Spanish, French, Italian, Japanese, Polish, Brazilian Portuguese and Simplified Chinese. The prompts at doors and hatches need OSF Settings 1.5.0. With an older one, or none, they are in English.

Each language is one file, `assets/translations/<language>/seamlessspaceships.json`, which OSF Settings reads from `SFSE/Plugins/OSF/Settings/translations`. `text` has the prompts, the rest is the settings page. The [OSF Settings localization guide](https://github.com/ozooma10/osf-settings/blob/main/docs/LOCALIZATION.md) describes the format. Anyone can add or replace a language there without a new build.

`tools/audit-hygiene.py` checks that no text is missing and that the page quotes the prompts as they are.

To read the page and the prompts of a ladder hatch in the game, build `ShipObserver` and `SettingsProbe` without `XSE_SF_MODS_PATH` and submit the test to the game queue with a language from `assets/translations`. It plays the installed OSF Settings and this mod alone, with private settings and saves.

```powershell
$bin = (Resolve-Path 'build\windows\x64\releasedbg').Path
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\Test-Languages.ps1' -ScriptArgs '-Language','de' -Payload "$bin\ShipObserver.dll","$bin\SettingsProbe.dll" -Purpose 'Read the settings page and the hatch prompts in German' -Wait
```

Look at `prompt-1` to `prompt-3` and `page` in the run's folder. The run fails if the game's language is not found, a text is missing or the player's own settings files change. It does not show "Close". At the open door of the Warwolf the crosshair did not find the door from any of five spots in the bay.

## Building

You need Visual Studio 2022 with C++ and [xmake](https://xmake.io).

```powershell
git clone --recurse-submodules <this repository>
xmake f -m releasedbg -y
xmake build
xmake test -v
python tools/audit-hygiene.py
```

If `XSE_SF_MODS_PATH` points to your mods folder, the build copies the DLL, its models and the optional plugin there. The game only loads that plugin once you activate it.

`tools/package-release.ps1` makes two archives: the mod, and the optional plugin on its own.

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

Run `xmake test -v` without the game. `TestBayDoorCallbacks` checks both opening callbacks and repeated presses during a crossing. `TestBayHullSearch` limits each lookup to one visit per distinct exterior door, ship and persistent cell, including repeated misses. Only references within 15 m of the door need a base form lookup. `TestCrossingAtSeam` checks boarding, leaving and closing the doors on a rotated ship.

The mod holds a bay open only if its hull is in `kHorizontalBayHulls` (`src/ShipPolicy.h`). Any other bay keeps its door shut and takes you through at once, because many modded bays have a wall behind the door. To support another walk-through bay, check its doorway, both what you see and what stops you, and add its hull there.

These modded bays were checked in the packs' own files:

- **Added to the table:** both Stability Pro bays of the Va'ruun Technical Institute, the Rev8 Hab of DP Aerospace, and the LB500, MT54, RVB1000 and LVB1000 bays of Matilija Aerospace.
- **No entry needed, because they use the game's own hulls:** Immersive Landing Ramps, All In One Ship Upgrades, Multiple Landing Bays, the Taiyo bay of LuxuryLines, and the Stroud Fore and Aft bays of DekCorp.
- **Wall behind the door, so they pass you at once:** Stroud Premium Edition 134LSE A, the LB750 and CLB30 bays of Matilija Aerospace, the Hope, Deimos and Stroud side-door bays of DekCorp, Dekzon Hope-4X, the Narwhal bay of OwlTech Echoes, OwlTech Nautilus, and the Hope X hangar of DP Aerospace.

For a live check, use a disposable save with Horizontal Bay Walk-Through enabled and a landed ship with the bay under test. Start outside the closed door. Activate it once, then repeat from inside.

- At a walk-through bay, stop between the two doors and try to close each one. Both should stay open, with no shove or extra trip. Walk through, step clear and press the door on your side again. Both should close. Repeat on the way out.
- Stroud Premium Edition 134LSE A, Matilija LB750 and CLB30, and any bay whose hull is not in the table, should transfer the player once without exposing the wall. Wait five seconds after each transfer to check for a delayed second move.
- Taiyo Ship Bed 200, Stroud Stability Pro and its Va'ruun Technical Institute version, the DP Aerospace Rev8 Hab, Matilija LB500 and MT54, and both doors of Matilija RVB1000 and LVB1000 should stay open until you walk through. Check that you cross without a shove or a visible wall and that the door closes after you move away.

Check the development log for `UncutBayInteriorWall` or `UnknownBayHull` on the first group and `Bay OPEN_HOLD` with `atSeam=true` on the second. Restore the disposable save between cases. The offline tests cannot verify the loaded plugins, collision or door animations.

The `PackBays` route does this live check for installed ship packs, without desktop input. `pack_ships.py` copies vanilla ships into a private plugin and swaps only their landing bay, as listed in [PackBays.json](tools/profiling/PackBays.json). At a bay that should open, the player walks through both ways with the game's own auto-move and shuts the doors behind them. At a bay with a wall, they have to arrive at the first press and stay there. Look for walls and gaps in the screenshots.

Some packs have a console that moves the ramp, so `PackBays.json` names it by its local form ID. There the run also raises the ramp first, moves it while the door is open, and checks the bay with `bBayAirlock=1` in safe and unsafe air. For each bay, `result.json` says whether the ramp was up after landing and whether it stayed up after an airlock passage that began with it up. At a ladder hatch the player is put through instead of climbing. For the Immersive Landing Ramps bays, use `'-With','Immersive Landing Ramps','-Bays','ILR NG-6,ILR Hope 4'`.

```powershell
$bin = (Resolve-Path 'build\windows\x64\releasedbg').Path
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1' -ScriptArgs '-Mode','Release','-Route','PackBays','-SkipBuild','-With',"Matilija's Aerospace,Stroud Premium Edition" -Payload "$bin\ShipObserver.dll","$bin\OSF Seamless Spaceships.dll","$bin\benchmark.json" -TimeoutMinutes 50 -Purpose 'Walk through the modded landing bays' -Wait
```

`-With` takes the names of MO2 mods, and full paths of folders with a pack that is not in MO2. `-Bays` limits the run to some names from the list. To add a bay, give its plugin, module, ship and how far to move it, so that its door meets the ship where the vanilla one did. The private plugin holds data of the game. Do not share it.

## Measuring the cost of a landed interior

Build the private probes with `pwsh -File tools/Test-ShipPerformance.ps1 -Mode Build`. For a requested local run, use the [game queue](../OSF%20Test%20Harness/GAME_QUEUE.md) with the game closed. This route uses the disposable fixture and sends no desktop input.

```powershell
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1' -ScriptArgs '-Mode','Profile','-Route','Residency','-ShipList','00055FBC','-Rounds','3','-Seconds','8','-SkipBuild' -Purpose 'Measure the Narwhal bay' -Wait
python tools/profiling/score.py artifacts/game-tests/<run-id> --out artifacts/metrics/<new-directory>
```

Use `00055FBF` for the Marathon. For the Stronghold (`00055FC2`), add `'-ClosedOnly'` to the argument array. Its inner door takes the player straight aboard, so it only supports the two closed-door measurements.

The player stands two metres from the bay door in first person. The route rotates the order of the states, waits three seconds after each change and takes first-round screenshots before timing. The private build holds the requested state independently of movement. The observer checks the door, mounted scene and player pose on every sampled update. Compare the two closed windows to isolate unloading. Compare the two loaded windows to isolate opening. The report measures game-thread intervals, process memory and GPU counters. It cannot establish presented FPS or how much memory the engine will retain over long sessions.

## Measuring performance mode

`Test-PerformanceMode.ps1` lands a ship at New Atlantis and records every frame while the player walks up, boards, stays inside, leaves and walks away. `-Mode On` and `Off` set performance mode. With `Held` the player stands still in the bay while the ship is open, shut and unloaded in turn. The ship is as large as the ship builder allows, 130 modules with 63 habs, or with `'-ShipName','Marathon'` the small one of the game. `big_ship.py` makes the large one from the game's own data for each run, so do not share it.

`<build>` is a folder outside `build` with `OSF Seamless Spaceships.dll`, `ShipObserver.dll`, for `Held` also `ShipProfile.dll`, and a copy of `assets`. The [OSF Rendering](../OSF%20Rendering) frame probe times what is shown. The runs need no keyboard, but the game window may come to the front, and moving the mouse over it then spoils a run.

```powershell
$probe = (Resolve-Path '..\OSF Rendering\artifacts\runs\<run>-FrameProbe\OSFRFrameProbe.dll').Path
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\Test-PerformanceMode.ps1' -ScriptArgs '-Build','<build>','-Mode','On','-FrameProbe',$probe,'-Rounds','2' -Payload '<build>\OSF Seamless Spaceships.dll','<build>\ShipObserver.dll',$probe -Purpose 'Measure the largest ship with performance mode on' -Wait
python tools/profiling/score_performance_mode.py artifacts/game-tests/<run with it on> artifacts/game-tests/<run with it off>
```

## Checking a lap and fast boarding on walk-in bays

The `Marathon` route uses the normal DLL and a disposable save. It runs around the hull, passing about 10 m in front of the bay, then lines up 16 m out. The first run must cross into the ship without moving more than 10 cm backward or off the doorway centerline. A successful retry from 4 m still counts as a failed first run.

Choose one ship per run with `-ShipList`. The driver and observer measure the path relative to the exterior door. The [course definitions](tools/profiling/BayCourses.json) set the lap corners and expected ship and door forms.

Ship | Bay | Ship list
---|---|---
Marathon (default) | Taiyo Ship Bed 200 Fore | `00055FBF`
Narwhal | Taiyo Ship Bed 200 Aft | `00055FBC`
Warwolf | Stroud Stability Pro Port | `00055FBA`
Vanquisher | Stroud Stability Pro Starboard | `001EAA02`

With permission for desktop input, add `'-Interactive'` to the script arguments and `(Resolve-Path 'tools\profiling\MarathonInput.cs').Path` to the payload. The driver holds W, sprints with Shift and presses E when the crosshair targets the door. It releases its keys on focus loss. The background command below uses the game's auto-move at 165% speed for the approach and activates the door by script.

Use the standalone `OSFRFrameProbe.dll` and adjacent build receipt from [OSF Rendering](../OSF%20Rendering/tools/character-snow/Build-FrameProbe.ps1). The probe records engine Present calls on Steam 1.16.244. The course checks the probe and the loaded mod against their build hashes.

```powershell
pwsh -File tools/Test-ShipPerformance.ps1 -Mode Build
$probe = (Resolve-Path '..\OSF Rendering\artifacts\runs\<frame-probe-run>\OSFRFrameProbe.dll').Path
$bin = (Resolve-Path 'build\windows\x64\releasedbg').Path
$list = '00055FBF'
$courses = (Resolve-Path 'tools\profiling\BayCourses.json').Path
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1' -ScriptArgs '-Mode','Release','-Route','Marathon','-ShipList',$list,'-Rounds','1','-Seconds','4','-FrameProbe',$probe,'-SkipBuild' -Payload $courses,$probe,"$bin\ShipObserver.dll","$bin\OSF Seamless Spaceships.dll","$bin\benchmark.json" -Purpose "Check lap and fast boarding on $list" -Wait
python tools/profiling/score.py artifacts/game-tests/<run-id> --out artifacts/metrics/<new-directory>
```

Score the capture even when the runner reports success. The scorer requires a detached lap, at least 7 m/s from 12 to 4 m, an interior mounted before the door starts opening, and a direct crossing without a loading screen. It reports the peak offset for the whole sprint and the separate movement after opening starts. It flags Present gaps above 33.3 ms for review and fails gaps above 50 ms.

For loading hitches, compare the logged request distance and call time with the first mounted sample. The scorer fails a request beyond 12 m. It reports the game update gap ending at that sample and the Present interval containing it. Check the full approach and crossing windows too, since a shorter mount frame can leave a stall a few frames later.

To check for drift on the ramp itself, use the same keyboard setup with `-Mode Control`. This omits the mod and sprints from 16 m to the activation distance without pressing E. The control measures the approach only.

## Checking landing bays as airlocks

The `Airlock` route uses the normal DLL with `bBayAirlock=1`, a disposable save and no desktop input. The pad at New Atlantis has good air, so the observer makes the game's own rule `ENV_CND_InBreathableAtmosphere_Any` fail while it runs.

It boards, leaves and changes its mind at the door. Then it puts Sarah on the ramp, before it moves and while it rises, and checks that they come off it and that the ramp stays up until they have followed, both ways. It also puts a stranger there and checks that the ramp goes back down and the door opens without it. After that it saves twelve times in a row, loads while the ramp is up, and checks that nothing changes in safe air. `-Rounds N` adds N-1 rounds of two saves and a load. It saves with `Game.RequestSave`, which runs in the game's main update like quicksaves and autosaves. Do not use the console's `save` command while the game runs on. It saves from a background worker, and 5 of 186 such saves hung or crashed the game. Choose one of the four ships in the table above with `-ShipList`. The Marathon is the default. The observer reads the ramp, both doors and the airlock keyword in every frame. The run fails if the ramp and a door are ever open together, or if the ramp, the doors or the keyword do not go back to normal.

```powershell
pwsh -File tools/Test-ShipPerformance.ps1 -Mode Build
$bin = (Resolve-Path 'build\windows\x64\releasedbg').Path
$route = (Resolve-Path 'tools\profiling\AirlockRoute.ps1','tools\profiling\BayCourses.json').Path
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1' -ScriptArgs '-Mode','Release','-Route','Airlock','-SkipBuild' -Payload ($route + "$bin\ShipObserver.dll","$bin\OSF Seamless Spaceships.dll","$bin\benchmark.json") -Purpose 'Check the landing bay airlock' -Wait
```

Add `'-With','Suit Protocol,OSF Animation,OSF Settings 1.4.0'` to load other MO2 mods as well. With Suit Protocol the player wears a suit, and the run also checks that the helmet comes off only once the ramp is up and goes on before the ramp comes down. Look at the `ramp-up` and `in-bay` screenshots for how much room is left in the bay.

The `LadderAirlock` route checks the ladder bays the same way, one after the other: Nova NG-6, Deimos 120LD Fore and Aft, and Hope 4. For fewer, add `'-Bays','Nova NG-6,Hope 4'`. Replace `AirlockRoute.ps1` and `BayCourses.json` in the payload with `LadderAirlockRoute.ps1`. The mod moves the lid of a hatch itself, so the observer goes by where the lid's pieces are. The player is put up through the open hatch and falls back down. The run does not climb the ladder, because that needs the keyboard.

`tools/Test-BaySaves.ps1 -Build <folder>` checks that a landed ship is still there after a save and a load at Cydonia. It opens the bay by console and as the E key does it, and saves at once and 8.5 s later. After E the game does not save for 7 s, so the run also fails if it does. `-Without` leaves the mod out, for comparison. Submit it to the queue in the same way.

If the game stands still, the run fails and, with WinDbg installed, writes down what every thread waits for. Read `frozen.txt` in the run's folder, or open `frozen.dmp`. If the game ends by itself, `logs\ShipCrash.txt` has every access violation with its stack, and `logs\ShipCrash-1.dmp` to `-3.dmp` the first few to happen in the airlock. The very first note is the recorder's own check. Leave the game window alone during a run. Moving it can turn the player around.

## Checking a native transition room

**Keep this ESM out of a normal game.** Starfield 1.16.244 can freeze moving a companion through these doors. The test dismisses Sarah in a disposable copy of the harness save. Its private observer guards the two places where the engine might try to move other objects during a cell scan. Any intervention fails the test. The shipping DLL stays unloaded.

Build the fixture in this repository and submit it through the local game queue with its validated seed. The run uses no keyboard or mouse input. If the sibling harness has `OSFBootProfile.exe` built, a stall during a cell change also records thread stacks in a `.prof` file.

```powershell
python tools/airlock-proof/transition_room.py
xmake build -y RoomObserver
$bin = (Resolve-Path 'build\airlock-proof').Path
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\airlock-proof\Test-TransitionRoom.ps1' -ScriptArgs '-Film' -Payload "$bin\OSFTransitionRoom.esm","$bin\RoomObserver.dll" -Purpose 'Check a native transition room between two interiors' -TimeoutMinutes 8 -Wait
python tools/airlock-proof/score_transition_room.py 'artifacts/game-tests/<run>-NativeTransitionRoom'
```

The only `coc` is to `OSFTransitionA` at setup. The endpoint doors use different bases and point at each other. Both name `OSFTransitionRoom` in the last field of `XTEL`. The room has a centered `TransitionCellBound` box and two matching doors with no teleport records. Check that Starfield gives those doors links to A and B after closing the entry door with the player inside the box.

The first round trip sets Y within each starting cell to isolate the door logic. The second uses auto-move across each threshold. Both use console activation and leave cell changes to the game. Keep the three origins apart. When Starfield sets up an inner door, it can fire another close callback before the player changes cells. The observer checks for a second positive volume test and fails the run if it has to stop a recursive transfer.

In the first experiment the projected space looked empty until the door closed and the player landed on a safety floor 60 cm below the exit. The second version builds the same 4 m square chamber in all three cells. Each has its own level floor, walls, ceiling, door frames and lights. The closed far door in each endpoint is a static copy of the working door's mesh. Only the chamber has two usable doors. The frames and doors sit 6 cm lower so the raised sill stays below the deck.

Matching the geometry alone left two black frames at each filmed cell change. The private SFSE helper now applies the game's request to skip the loading screen as soon as the door queues the move. It waits for `PositionPlayer` to return before re-enabling deferred Havok additions. Starfield still chooses the destination and places the player.

Three fresh starts on 1.16.244 passed six round trips, three on foot. All 24 transfers returned at deck height. The largest observed height change was 1.4 mm. Two on-foot round trips were filmed, with no blank frames in 3,989 captured. This covers a solo player in fixed interiors. Companions can still freeze travel, and the test does not establish that a docked ship will stay loaded. See `world.seamless_transitions_core` in OSF RE for the captures, companion lock and close callback.

`-Film` uses the sibling OSF Seamless recorder and the harness's `OSFTestInput.exe`. Allow about 2 GB for both clips. The offline scorer uses NumPy, Pillow and the sibling `flight.py`. Omit `-Film` to check travel and height alone. The scorer requires both videos for a pass.

The run checks eight transfers and a height error under 1 cm, including at the return from `PositionPlayer`. The scorer compares the central view before and after each entry, checks for blank frames throughout both walks and checks the half second around each of the four filmed transfers. A gap of 100 ms or more or a mean grayscale change of 10 levels out of 255 between frames in that window fails the check. Inspect `visibility.json` for capture gaps. A recording can miss shorter interruptions.

Look under `artifacts/game-tests/<run>-NativeTransitionRoom`. The screenshots cover both sides of each cell change. Compare them with the parent cell and position in `result.json`. In `logs/RoomObserver.log`, A, B, RA and RB report the door ID, open state, linked door, transition cell and native inside test in that order. An inside value of -1 means the test did not run. The three cell states are A, B and room. State 6 is loaded and 10 is attached.

### Checking a docked ship and station

Stages 3 and 4 use a separate test ESM and the same private observer. **Use only the isolated queue run.** It changes the home ship in the disposable game, dismisses the companion and moves test fixtures into two existing interiors. The setup is temporary. Keep the observer and ESM out of normal play and saves.

```powershell
python tools/airlock-proof/transition_room.py --docked
xmake build -y RoomObserver
$bin = (Resolve-Path 'build\airlock-proof').Path
& '..\OSF Test Harness\Submit-GameRun.ps1' -Script 'OSF Seamless Spaceships\tools\airlock-proof\Test-TransitionRoom.ps1' -ScriptArgs '-Docked','-Film' -Payload "$bin\OSFDockedRoom.esm","$bin\RoomObserver.dll" -Purpose 'Compare the native airlock and stock boarding at The Eye' -TimeoutMinutes 8 -Wait
python tools/airlock-proof/score_transition_room.py 'artifacts/game-tests/<run>-DockedTransitionRoom'
```

The setup gives the player a Silent Runner, travels to The Eye and calls `InstantDock`. The observer follows the home ship's live door link to the station. A direct round trip through the original pair establishes which cells own the ships. The occupied vessel moves to `GalaxyCell` and the other one sits in `scTheEye`. Check **both** parents again after each crossing. The ship can lose the link a moment after a successful move.

The observer uses the two original docking doors as anchors. It puts separate test doors 4.6 m back in the passages, leaving the original door records and docking hardware intact. The pilot's initial placement and facing are scripted. Both filmed crossings use auto-move and scripted door activation. Starfield links the inner doors, chooses the destinations and positions the player. The test checks height relative to the local deck because the two interiors have different floor elevations.

The observer starts the ship's own interior loader on approach. Without this step the ship's original corridor disappeared on return. The ship, chamber and station each have a HopeTech passage. Starfield tries to move even the chamber's static passage during a transfer. The helper holds this one fixture reference in place and records each occurrence as `Held chamber lining`. Any other attempted object transfer or recursive close fails the test.

**Stage 3 baseline on 1.16.244.** In `20261230-182643-631-DockedTransitionRoom` all four moves succeeded and the stock doors stayed linked. The home ship still lost The Eye as its docking partner shortly after the return. Direct boarding held the dock.

**Stage 4 diagnosis.** Starfield normally releases and reclaims the ship's docking marker while changing cells. The failing return finished that sequence correctly. In `20261230-184127-075` a second release came 209 ms after `PositionPlayer` returned, during cleanup of The Eye's exterior. The occupied marker (`00014C2B`) lives in a different cell from the walkable corridor. Watching just the two doors missed the disconnect. See `world.seamless_transitions_core` in OSF RE for the trace and controls.

Starfield requested Narion (`0005E630`) when reboarding the docked ship in Alpha Centauri (`0005E60A`). Changing systems unloaded the exterior that owned the marker. In `20261230-193118-753` the observer preserved the exterior placements and kept Alpha Centauri selected without intervening in marker cleanup. All 60 samples kept the dock and both stock doors linked. The original camera setup still ran.

The Stage 4 proof at `234b9d3` used the known Alpha Centauri system and retained the galaxy handle in the chamber. The first attempt with the live lookup stopped in the chamber at 35.9 cm off center, beyond the 35 cm limit. The repeat in `20261230-193745-188` allowed the galaxy to detach and tried resolving the system from the partner. It never logged a correction and lost the dock again. In the fixed-system run the intentional undock cleared both doors and the partner. No blank frames were detected in 2,253 frames, but a 102 ms capture gap near a transfer limits that evidence. Lighting still changes abruptly. These findings cover a scripted solo walk between the Silent Runner and The Eye on 1.16.244 only.

**Stage 5 candidate, awaiting live verification.** The private observer now resolves the current body's system before entering the chamber in each direction. It retains orbit independently of lookup success. The Eye and the Silent Runner remain the control. See the [experiment and stop conditions](tools/airlock-proof/HANDOFF.md#first-stage-5-experiment-awaiting-a-live-run). Check `dock.system` for agreement with the native station arrival and an actual correction on return. Older recordings lack this evidence.

In `visibility.json`, check `dock.docked`, `dock.originalDoorsLinked`, `dock.matchesStock`, `dock.placement` and `dock.exteriorsLoaded` separately from `dock.confirmed`, which checks the four moves. The script takes a fresh reading after a five-second hold, then calls `InstantUndock`. Only a later reading with no partner and both door links cleared counts as `dock.undockedOnRequest`. The scorer also checks for lost detail at both exits and on the settled ship. Inspect those views yourself. The game can report both models loaded while displaying only space. The top-level `passed` includes the footage and lighting checks.

Use `-Docked` without `-Film` for screenshots and logs alone, or `-Docked -Survey` for direct boarding only. Run the offline scoring tests with `python -B -m unittest discover -s tools/airlock-proof`.

## Loading an existing save in space

Use a save made aboard the home ship, either flying (`Orbit`) or docked (`Docked`). Run `xmake build -y ShipObserver`. The local queue starts a fresh game with a private copy of the save and its matching `.osf` and `.sfse` files. It sends no desktop input.

```powershell
$submit = '..\OSF Test Harness\Submit-GameRun.ps1'
$scriptPath = 'OSF Seamless Spaceships\tools\Test-ShipLoad.ps1'
$observer = (Resolve-Path 'build\windows\x64\releasedbg\ShipObserver.dll').Path
$save = (Resolve-Path '<existing save>.sfs').Path
$inputs = @('-Save',$save,'-Observer',$observer,'-Expected','Orbit')
$pins = @($save,$observer)
foreach ($ext in '.osf','.sfse') {
    $sidecar = [IO.Path]::ChangeExtension($save,$ext)
    if (Test-Path -LiteralPath $sidecar) { $pins += $sidecar }
}
& $submit -Script $scriptPath -ScriptArgs $inputs -Payload $pins -Purpose 'Load the ship without the mod' -Wait

$control = (Resolve-Path 'artifacts\game-tests\<control run>\result.json').Path
$zip = (Resolve-Path 'build\release\<release>.zip').Path
& $submit -Script $scriptPath -ScriptArgs ($inputs + @('-Control',$control,'-Package',$zip)) -Payload ($pins + @($control,$zip)) -Purpose 'Load the same ship with the release' -Wait
```

For a save that needs other mods, add `'-With','Mod A,Mod B'` to `$inputs` and the paths to their required masters to `$pins` for both runs. Keep saves private.

Check `result.json` under `artifacts/game-tests` for the first observation, eight seconds later and after reloading the same file. Each time the ship must own the player's cell. Compare the ship name, base, docking partner and player position with the control. A metre of movement fails the comparison. Check `settled.png` and `reload.png` for missing interiors or a misplaced camera.

## Checking the camera after takeoff

The `Takeoff` route uses the [OSF Test Harness game queue](../OSF%20Test%20Harness/GAME_QUEUE.md), its fixture save and a temporary MO2 profile. It takes keyboard focus. Run it only with permission for desktop input. Build `ShipObserver` with `xmake build -y ShipObserver`. Use a local directory containing the DLL and INI for both Max-Q and Soft Landing. Keep these files out of the mod package.

For each boarding method, submit `OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1` through `Submit-GameRun.ps1` with `-Route Takeoff -Interactive -SkipBuild -FlightPlugins <plugins directory> -Boarding <method>`. Pin the observer and both flight DLLs with `-Payload`.

1. Use `-Mode Control` to fly without OSF Seamless Spaceships.
2. Use `-Mode Release -PackageRoot <unpacked mod directory>` for each OSF Seamless Spaceships build to compare. Pin its DLL too.

| Method | Starting view | Boarding action |
| --- | --- | --- |
| `Cockpit` (default) | First person | Choose Cockpit at the Stroud bay. |
| `ThirdPerson` | Third person | Choose Cockpit at the same bay. Leave subsequent camera changes to the game and mods. |
| `Walk` | First person | Open the Stroud bay and walk through. |
| `Ladder` | First person | Open the Nova hatch and climb. The observer must see a ladder traversal. |

For Walk and Ladder the control uses the game's Board action at the same entrance. With OSF Seamless Spaceships the runner can activate the open hatch again to begin climbing. After recording the player on foot inside, it moves them near the pilot seat in the same cell and activates the chair. Check the boarding pictures before comparing flights.

The runner takes off, waits for Max-Q to finish and holds Get Up. The check uses Max-Q's debug log to verify the player piloted the ship and left the seat in the same interior. On this fixture the controls use first person (0) in the pilot seat and in orbit. Getting up restores the initial on-foot view, including third person (20). The camera stack should be empty at all three points. This route does not fly a landing.

Compare the `in-orbit` and `on-foot` screenshots in `artifacts/game-tests` across runs. A correct state alone cannot prove the view looks right. Check the loaded DLL hashes and temporary cleanup in `result.json`. To repeat the camera checks on an existing capture, dot-source `tools/profiling/Takeoff.ps1` and run `Test-FlightViews <run directory>`. This reads `events.jsonl`, the screenshots and the saved Max-Q log without touching the game.

## License

GPL-3.0 with an exception for linking against the game and modding libraries. See [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).
