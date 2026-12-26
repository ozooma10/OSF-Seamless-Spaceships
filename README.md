# OSF Seamless Spaceships

A Starfield SFSE plugin that lets you board and leave ships without a loading screen.

## What it does

- **Landed ships:** board and leave with no fade and no loading screen, whether the ship is yours or not. The same goes for the ways straight to and from the cockpit.
- **Walk-in landing bays** (Taiyo Ship Bed 200 and Stroud-Eklund Stability Pro): the bay door opens onto the real ship interior and you simply walk through, in either direction. Walking out, you can turn around and look back into the ship.
- **Docked ships and starstations:** go through the airlock, or from cockpit to cockpit, with no loading screen.
- Your own ship and starstations load as you come near. Other ships load when you use their door, so expect a short pause at ladder hatches and airlocks. Loading them earlier would start their boarding encounter before you are aboard.
- Travel autosaves still happen. They wait until you are out of the doorway.

## Limits

- **Ladder bays are not walk-in.** Nova Galactic NG-6, Deimos 120LD and Hopetech Hope 4 bays take you aboard or out at once, without a climb. So do airlocks, the cockpit prompts, walk-in bays with a docking door on the inside, and bay doors the mod does not know.
- **A shut bay is not walk-in during a fight.** Its door opens and takes you straight aboard or out, still without a loading screen. A bay that was already open stays open and walk-in. Your own ship does not load ahead during a fight, so expect a short pause if it was not loaded yet.
- **Space battles and conversations bring the loading screen back** for all ship doors and cockpit prompts.
- **Doors inside a starstation keep their loading screen.** So do the airlocks of some quest ships and stations, such as the UC Vigilance, the Siren of the Stars and SY-920. The game unloads space when you enter those and loads it again when you leave.
- **Walking in needs 1 GB of free memory** while the ship is not loaded yet. With less, a walk-in bay takes you aboard at once, still without a loading screen.
- **One version of the game.** The mod only runs on Starfield 1.16.244. On any other version SFSE says at the start that it is incompatible and leaves it out.

## Requirements

- Starfield 1.16.244
- [SFSE](https://www.nexusmods.com/starfield/mods/106)
- Address Library for SFSE Plugins with `versionlib-1-16-244-0.bin`

Install it with a mod manager, or copy the `SFSE` folder into `Data`.

## Settings

All settings are in `SFSE/Plugins/OSF Seamless Spaceships.ini`, each with a short explanation. They are read when the game starts.

## Building

You need Visual Studio 2022 with C++ and [xmake](https://xmake.io).

```powershell
git clone --recurse-submodules <this repository>
xmake f -m releasedbg -y
xmake build
xmake test -v
python tools/audit-hygiene.py
```

If `XSE_SF_MODS_PATH` points to your mods folder, the build copies the plugin there.

## License

GPL-3.0 with an exception for linking against the game and modding libraries. See [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).
