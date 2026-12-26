# Nexus page

- **Title:** `Seamless Spaceships - Board Without Loading Screens`. Other mods remove the loading screens of take-offs and
  landings, so the title has to say that this one is about boarding.
- **Summary:** `nexus-summary.txt`
- **Description:** `nexus-page.bbcode`. It is text only and can be pasted as it is. A video goes under the second paragraph:
  `[center][youtube]VIDEO_ID[/youtube][/center]`

- **Category:** Gameplay
- **Tags:** Gameplay, Quality of Life
- **Requirements:** [SFSE](https://www.nexusmods.com/starfield/mods/106) and
  [Address Library](https://www.nexusmods.com/starfield/mods/3256). Add them in the form as well as on the page.
- **Main file:** the archive from `tools/package-release.ps1`, named `Seamless Spaceships`, with the version from `xmake.lua`.
  File description: `For Starfield 1.16.244.0 (Steam). Needs SFSE and Address Library.`
- **Permissions:** they have to fit the GPL-3.0, so allow changes and uploads elsewhere under the same license, with credit.
- **AI disclosure:** the upload form asks about it. The owner answers that.

The page stands on its own and has no OSF branding. "OSF" is only in it where a file, a link or another mod has that name.

## Pictures

Plain screenshots, in a lit place such as the New Atlantis spaceport by day, without the HUD and the performance overlay.

1. From inside the cabin, looking out through the open bay door at the city. Use this as the main image, because it explains the
   mod without words.
2. From the ramp, looking into the lit cabin.
3. Third person, halfway through the doorway.
4. On the ladder of an NG-6 bay, with the hatch open above.
5. A docked starstation, just inside the airlock.

## Before publishing

1. Play the climb once in the release build, in and out, at a ladder bay, and skip it there once with the Jump key. To
   release without it, set `bLadderHatchClimb` to 0 and take the climb out of the summary, "Landed ships", "Companions",
   "What still loads" and "Settings".
2. The models in `Meshes` and `Geometries` are loose files. Try the archive on a setup that does not load loose files, and see
   what an open hatch looks like there.
3. The archive has no notices for spdlog and CommonLibSSE. OSF Locomotion ships them in `packaging/licenses`.
4. Install, update and remove the mod in the middle of a save once, because the page says that this is safe.
5. Try it together with [Seamless Planet Takeoffs](https://www.nexusmods.com/starfield/mods/17719),
   [Max-Q](https://www.nexusmods.com/starfield/mods/19184), [Deorbit](https://www.nexusmods.com/starfield/mods/19262) and
   [Seamless Loading Screens](https://www.nexusmods.com/starfield/mods/18239). The page says that none of this is tested.
6. Make the GitHub repository public, because the page links to it.
