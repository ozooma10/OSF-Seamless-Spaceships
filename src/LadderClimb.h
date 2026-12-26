#pragma once

#include "LadderRoutes.h"

#include <cstdint>

// The game's own ladder climb, on the rungs of the hatch in a landing bay or of a docking hatch in a ship's ceiling. For as
// long as a climb takes, this makes the game treat that hatch as one of its ladders. The game takes only routes with a
// walkable floor at both ends, and there is none at the top, so the check for that is answered here. The whole climb is on
// the lower side: on the way up the cells change as soon as the player has got off the ladder, and on the way down they
// change first. Nothing of this is ever in a save.
//
// Everything here except the hooks is for the game thread only.
namespace OSF::Seamless::LadderClimb
{
    enum class Progress : std::uint8_t
    {
        kNone,
        kWaiting,  // to start
        kUnderWay,
        kEnded,   // for one frame
        kRefused  // for one frame. The game would not start it
    };

    [[nodiscard]] bool AreHooksInstalled();

    // The game has no climbs for a ladder that leans.
    [[nodiscard]] bool IsUpright(const RE::TESObjectREFR& hatch);

    // The climb starts once the player is in the cell of that hatch.
    void               Request(std::uint32_t hatchId, const LadderShape& ladder);
    void               DropRequest();
    [[nodiscard]] bool IsRequested();
    [[nodiscard]] bool IsUnderWay();

    // Once a frame while the player is in that cell. Starts the climb that was asked for, in third person like every climb of the
    // game. The end of the climb brings first person back.
    [[nodiscard]] Progress Advance(RE::PlayerCharacter& player);

    // Before the hatch closes, also for a save. Puts a player who is on the ladder, or about to climb down it, at the foot.
    void Stop();
    // The world is going away, and the game clears its routes by itself.
    void Forget();
}
