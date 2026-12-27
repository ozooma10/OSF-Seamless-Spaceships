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

## License

GPL-3.0 with an exception for linking against the game and modding libraries. See [LICENSE](LICENSE) and [EXCEPTIONS](EXCEPTIONS).
