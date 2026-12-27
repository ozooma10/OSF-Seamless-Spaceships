# OSF Seamless Spaceships

lets you board and leave ships without a loading screen.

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

## Checking the camera after takeoff

The `Takeoff` route uses the [OSF Test Harness game queue](../OSF%20Test%20Harness/GAME_QUEUE.md), its fixture save and a temporary MO2 profile. It takes keyboard focus. Run it only with permission for desktop input. Build `ShipObserver` with `xmake build -y ShipObserver`. Use a local directory containing the DLL and INI for both Max-Q and Soft Landing. Keep these files out of the mod package.

Submit `OSF Seamless Spaceships\tools\Test-ShipPerformance.ps1` twice through `Submit-GameRun.ps1`. Both runs use `-Route Takeoff -Interactive -SkipBuild -FlightPlugins <plugins directory>`. Pin the observer and both flight DLLs with `-Payload`.

1. Use `-Mode Control` to fly without Seamless Spaceships.
2. Use `-Mode Release -PackageRoot <unpacked mod directory>` to repeat with Seamless Spaceships. Pin its DLL too.

The route chooses Cockpit at the Stroud bay in first person, takes off, waits for Max-Q to finish and holds Get Up. First person (0) also works in flight. The check uses Max-Q's debug log to verify the player piloted the ship and left the seat. It checks the camera states and ship interior across those steps. This route does not fly a landing.

Compare the `in-orbit` and `on-foot` screenshots in `artifacts/game-tests` across runs. A correct state alone cannot prove the view looks right. Check the loaded DLL hashes and temporary cleanup in `result.json`. To repeat the camera checks on an existing capture, dot-source `tools/profiling/Takeoff.ps1` and run `Test-FlightViews <run directory>`. This reads `events.jsonl`, the screenshots and the saved Max-Q log without touching the game.

## License

GPL-3.0 with an exception for linking against the game and modding libraries. See [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).
