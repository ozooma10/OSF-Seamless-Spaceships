#pragma once

// Private test build only: the "airlock-proof" target in xmake.lua compiles this, a release never does.
// Puts a rough room behind a docking door in a wall, to learn whether the player can walk into one: whether a model the mod
// adds can carry them, what else blocks the way, and whether the room is drawn and lit. Nothing of this is ever in a save.
// tools/airlock-proof/Test-AirlockRoom.ps1 writes the commands to <Documents>\My Games\Starfield\SFSE\OSFAirlockProof.
// A place is given in the door's own space: x across the wall and away from the room the door is in, y along the wall, z up
// from the floor, in meters.
//   list <cell>                       docking doors and black panels in a loaded cell
//   near <ref> <meters>               everything drawn that may reach that close to the middle of the doorway
//   at <ref> <x> <y> <z>              that place in the world, and the heading that looks straight out through the door
//   piece <ref> <x> <y> <z> <yaw> <model>   adds a copy of a model with its collision
//   pass <ref>                        hides a ref and lets the player, and only the player, through it
//   rays <ref> <fromX> <toX>          where straight lines across the wall first meet something that stops the player
//   floor <ref> <fromX> <toX>         how high the floor is from there to there
//   walk <ref> <toX> <auto|push>      walks the player across the wall, colliding like any walk. See WALK in the log
//   glide <ref> <toX>                 carries the player across instead, through whatever is there
//   drawn <ref> <meters>              the models drawn around the doorway, whichever cell or ship they belong to
//   hide <ref> <name>                 hides everything in the same drawn scene whose name starts that way
//   hull <ref> <name>                 hides the parts of the ship's outer hull with that in their names
//   clear                             takes all of it back
namespace OSF::Seamless::AirlockProof
{
    // Once a frame on the game thread.
    void OnFrame();
}
