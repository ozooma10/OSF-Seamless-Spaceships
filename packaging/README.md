# OSF Seamless Spaceships release-page kit

Artwork and copy for the Nexus page.

## Contents

| File | Size | Use |
| --- | ---: | --- |
| `branding/osf-seamless-spaceships-patch.{svg,png}` | 1024x1024 | Nexus main image |
| `branding/osf-seamless-spaceships-patch-emblem.{svg,png}` | 1024x1024 | Patch with the name only on the rim, for avatars |
| `branding/osf-seamless-spaceships-header.{svg,png}` | 1600x520 | Banner at the top of the description |
| `section-headers/svg/*.svg`, `section-headers/*.png` | 1300x130 | Section dividers |
| `nexus-page.bbcode` | - | Page description |
| `nexus-summary.txt` | - | Nexus summary |

The SVGs are the sources. To render one again, open it in Edge at its own size with a transparent background.

## Brand

- **Title:** `OSF Seamless Spaceships - Board Without Loading Screens`. Other mods remove the loading screens of take-offs and
  landings, so the title has to say that this one is about boarding.
- **Tagline:** `Just step aboard`
- **Promise:** no loading screen at ship doors. Say "walk in" only for the Taiyo and Stroud-Eklund bays, "climb" for the
  ladder bays and "at once" for airlocks and the cockpit.
- **Emblem:** a landed ship from behind, its bay open and lit, with somebody walking aboard.
- **Colour:** cabin-light yellow. The other mods have amber (Animation), teal (UI), sage (Settings), violet (Identity), coral
  (Locomotion) and visor blue (True First Person).

| Role | Colour |
| --- | --- |
| Emblem | `#ffd84f` |
| Cabin light | `#fff3c4` |
| Patch border | `#dcae26` |
| Border stitch | `#5e4a10` |
| Rules | `#e2b732` |
| Stars | `#ffe487` |
| Title gradient | `#ffeeb0`, `#ffd84f`, `#e6b422` |

## Pictures to take

Use a lit place, such as the New Atlantis spaceport by day. Hide the HUD and the performance overlay.

1. From inside the cabin, looking out through the open bay door at the city. This is the picture that explains the mod, so put
   it first in the gallery.
2. From the ramp, looking into the lit cabin.
3. Third person, halfway through the doorway.
4. The open bay at night, seen from the ground.
5. On the ladder of an NG-6 bay, with the hatch open above.
6. A docked starstation, just inside the airlock.

For the video, show the game's own loading screen once, then one walk from the ground to the pilot seat without a cut. Never cut,
fade or speed up the moment somebody goes through a door, because that moment is the claim.

## Before publishing

1. **The ladder climb has to work in the release build.** The page describes it, and on 2026-12-26 it was still being built. To
   release without it:
   - Summary: replace "climb the ladder hatch" with "go up through the ladder hatch".
   - What changes: replace the "Ladder bays" text with "The hatch takes you aboard at once."
   - Your landing bay: replace "Climb the ladder. As on [...] third person." with "The hatch takes you aboard at once."
   - What still loads and Settings: take out "or climb" and "or climbing". In "Companions", take out "or climb".
2. `tools/package-release.ps1` packs only the DLL, the INI and the texts. The climb also needs `assets/Meshes` and
   `assets/Geometries`.
3. Those are loose files. Try the archive on a setup that does not load loose files, and see what an open hatch looks like there.
4. The archive has no notices for spdlog and CommonLibSSE. OSF Locomotion ships them in `packaging/licenses`.
5. Bring the repository's `README.md` in line. It says that ladder bays are not climbed.
6. Install, update and remove the mod in the middle of a save once, because the page says that this is safe.
7. Try it together with a seamless take-off or landing mod. People will ask, and the page says nothing about it yet.
8. Make the GitHub repository public, because the page links to it.
9. Upload the pictures and replace every `{{...}}` in `nexus-page.bbcode`.
