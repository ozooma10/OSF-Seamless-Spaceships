# OSF Seamless Spaceships

A Starfield SFSE plugin that lets you board and leave your ship without a loading screen.

## What it does

- **Landed ship:** board, leave, and go straight to or from the cockpit with no fade and no loading screen.
- **Walk-in landing bays:** the bay door opens onto the real ship interior and you simply walk through, in either direction. This works for the Taiyo Ship Bed 200 and the Stroud-Eklund Stability Pro. Walking out, you can turn around and look back into your ship.
- **Docked ships and starstations:** go through the airlock, or from cockpit to cockpit, with no loading screen.
- The interior loads in the background as you come closer, so it is there when you open the door.
- Lighting eases over to the other side while you walk through. Companions follow a few steps behind you.
- Travel autosaves still happen. They wait until you are out of the doorway.

Landing bays with a ladder (Nova NG-6, Deimos 120LD, Hope 4) and docking doors move you at once when you press `[E]`, without a loading screen.

By default this only applies to your home ship when landed. Ships that are not yours can take off while you board them.

## Requirements

- Starfield 1.16.244.0 on Steam. On any other version the plugin does nothing.
- [SFSE](https://www.nexusmods.com/starfield/mods/106)
- Address Library for SFSE Plugins with `versionlib-1-16-244-0.bin`
- [OSF Locomotion](https://github.com/ozooma10/OSF-Locomotion/releases) 1.0.0 or newer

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
