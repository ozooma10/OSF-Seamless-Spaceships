# OSF Seamless Spaceships

A Starfield SFSE plugin that lets you board and leave your ship without a loading screen.

## What it does

- **Landed ship:** board, leave, and go straight to or from the cockpit with no fade and no loading screen.
- **Walk-in landing bays:** the bay door opens onto the real ship interior and you simply walk through, in either direction. Walking out, you can turn around and look back into your ship.
- **Docked ships and starstations:** go through the airlock, or from cockpit to cockpit, with no loading screen.
- Travel autosaves still happen. They wait until you are out of the doorway.

## Requirements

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
