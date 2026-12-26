#pragma once

#include "EngineBindings.h"

#include <cstdint>

// The hatches between docked ships. The game's own clip only unlatches the lid, and then the player is on the other side. Here
// the lid opens the rest of the way first, on top of that clip, and the one the player arrives at shuts behind them. The game
// still decides whether the hatch opens, and plays its own clip and sounds. Only what is seen of the lid moves.
//
// To a hatch in the ceiling the player climbs its ladder, and is taken to the other side as their head goes through. All of
// that climb is in the ship they leave, as there is seldom a ladder that goes on from there: most ships have their hatch in
// the ceiling too, and stations have doors in walls.
namespace OSF::Seamless::DockedHatch
{
    // Everything here except Forget is for the game thread only.

    // For a door that has begun to open for the player. When its lid cannot open, the game simply carries on.
    void               Open(const Engine::DoorInfo& door, RE::PlayerCharacter& player);
    [[nodiscard]] bool IsOpening(std::uint32_t doorId);

    // For a door to a docked ship that the game wants to take the player through. True when that has to wait for the lid and
    // the climb.
    [[nodiscard]] bool HoldSwitch(const Engine::DoorInfo& door);

    // At most one of the two, and for one frame.
    struct FrameResult
    {
        RE::TESObjectREFR* goThrough{ nullptr };  // the switch that had to wait can go ahead
        RE::TESObjectREFR* shut{ nullptr };       // the player has let go of its ladder, and the game still has it open
    };
    [[nodiscard]] FrameResult OnFrame(double nowMs);

    // Whichever way the game has moved them.
    void               OnPlayerMoved(const RE::PlayerCharacter& player, bool isSeamless);
    [[nodiscard]] bool IsLidMoving();

    // Before a save, a load, or when the player leaves some other way. Returns the hatch that was about to take the player
    // through, if any. The game still has that one open, and a save would keep it so.
    [[nodiscard]] RE::TESObjectREFR* SnapShut(const char* reason);

    // The world is going away, and nothing in it may be touched any more.
    void Forget();
}
