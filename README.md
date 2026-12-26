# OSF Seamless Spaceships

A Starfield SFSE plugin that lets you board and leave ships without a loading screen.

## What it does

- **Landed ships:** board and leave with no fade and no loading screen, whether the ship is yours or not. The same goes for the ways straight to and from the cockpit.
- **Walk-in landing bays** (Taiyo Ship Bed 200 and Stroud-Eklund Stability Pro): the bay door opens onto the real ship interior and you simply walk through, in either direction. Walking out, you can turn around and look back into the ship.
- **Ladder bays** (Nova Galactic NG-6, Deimos 120LD and Hopetech Hope 4): the hatch opens and you climb the ladder with the game's own animations, up or down. You can also boost up or drop through the open hatch.
- **No time to climb?** Look at the hatch and press your Jump key (Space, or Y on a controller) instead of E, and the hatch takes you to the other side without the climb. This works at the hatches of ladder bays and at docking hatches in the ceiling.
- **Docked ships and starstations:** go through the airlock, or from cockpit to cockpit, with no loading screen. A hatch in the ceiling opens and you climb its ladder, and as your head goes through you are on the other side. A hatch in the floor opens before it takes you across, which adds about half a second. The one you arrive at shuts behind you.
- **Your ship's landing ramp:** look at it and press E to close or open it, from outside or from inside the bay. It still comes down by itself when you land.
- Your own ship and starstations load as you come near. Other ships load when you use their door, so expect a short pause at the hatch of a ladder bay and at airlocks. Loading them earlier would start their boarding encounter before you are aboard.
- Travel autosaves still happen. They wait until you are out of the doorway.

## Limits

- **Some doors take you aboard or out at once**, without a walk or a climb: airlocks, the cockpit prompts, the Starborn ship, walk-in bays with a docking door on the inside, bay doors the mod does not know, and ladder hatches when the game cannot start the climb.
- **Docking doors in walls only unlatch** before they take you across, as in the game itself, because there is solid wall right behind them. A docking hatch in the floor also stays shut while you stand on it.
- **You only climb up to docking hatches in the ceiling**, and from there to the other side is a cut, because two docked hatches are seldom above each other. In a fight the hatch takes you across without a climb. From behind the ladder, you first walk around it by yourself. If something is in the way there, the hatch takes you across without a climb too.
- **You only climb in third person**, as on the game's other ladders. If you play in first person, that comes back when you step off.
- **You cannot jump or reload while you look at a hatch with a ladder**, because the prompt has those keys. In a fight you can.
- **A shut bay is not walk-in during a fight.** Its door or hatch takes you straight aboard or out, still without a loading screen. A bay door that was already open stays open and walk-in. An open hatch shuts, unless you are on its ladder. Your own ship does not load ahead during a fight, so expect a short pause if it was not loaded yet.
- **Space battles and conversations bring the loading screen back** for all ship doors and cockpit prompts.
- **Doors inside a starstation keep their loading screen.** So do the airlocks of some quest ships and stations, such as the UC Vigilance, the Siren of the Stars and SY-920. The game unloads space when you enter those and loads it again when you leave.
- **Walking or climbing in needs 1 GB of free memory** while the ship is not loaded yet. With less, the bay takes you aboard at once, still without a loading screen.
- **Only your own ship's ramp has a prompt**, and only while the ship is on the ground. If you closed it, open it again before you remove the mod, because the game itself has no prompt for it.
- **One version of the game.** The mod only runs on Starfield 1.16.244. On any other version SFSE says at the start that it is incompatible and leaves it out.

## Requirements

- Starfield 1.16.244
- [SFSE](https://www.nexusmods.com/starfield/mods/106)
- Address Library for SFSE Plugins with `versionlib-1-16-244-0.bin`
- Optional: [OSF Settings](https://www.nexusmods.com/starfield/mods/18326) 1.3.1 or later, for the settings menu

Install it with a mod manager, or copy the `SFSE`, `Meshes` and `Geometries` folders into `Data`.

The game has to load loose files, or part of the ladder and the walls around it are missing while a hatch is open. Mod Organizer 2 can see to that by itself ("Automatic Archive Invalidation" in the profile). Otherwise put this into `Documents\My Games\Starfield\StarfieldCustom.ini`:

```ini
[Archive]
bInvalidateOlderFiles=1
sResourceDataDirsFinal=
```

## Settings

With [OSF Settings](https://www.nexusmods.com/starfield/mods/18326) installed, the **Seamless Spaceships** page of its menu turns these on or off while you play:

- the whole mod
- walking through bay doors
- climbing ladders
- opening and closing the landing ramp

An open bay or hatch shuts when you change one of the first three. If you closed your ship's landing ramp, open it before you turn off the ramp or the mod. A ship that loaded while the mod was off takes you through its bay door at once until it loads again.

All settings are in `SFSE/Plugins/OSF Seamless Spaceships.ini`, each with a short explanation. They are read when the game starts. Those four only count there without OSF Settings.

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

## Performance

See the [performance baseline and hotspots](docs/PERFORMANCE.md) and [benchmark instructions](docs/BENCHMARK.md) for the repeatable ship routes, recorded metrics and comparison tools.

## License

GPL-3.0 with an exception for linking against the game and modding libraries. See [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).
