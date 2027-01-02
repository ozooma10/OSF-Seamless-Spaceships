#pragma once

#include "DockedAirlockPolicy.h"

#include <cstdint>

// The airlock between the player's docked ship and a starstation (bDockedAirlock). It needs the optional plugin with the three
// rooms (DockedAirlockPolicy.h). Two of them come out of their holding cells while the ship is docked and there is room for
// them, and go back before anything that could keep them: a save, another way to move, the ship builder. The docking doors
// themselves stay as they are behind the rooms, so without this the game does what it always did.
namespace OSF::Seamless::DockedAirlock
{
    // Looks after its own hooks. Without one of them there is no airlock, and the rest of the mod does what it does without one.
    void OnPluginLoad();
    void OnDataLoaded();

    // For any thread
    [[nodiscard]] bool          IsChamber(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] bool          IsAirlockDoor(std::uint32_t doorId) noexcept;
    [[nodiscard]] bool          IsInnerDoor(std::uint32_t doorId) noexcept;
    // The handle of the docking door behind the room that this is the outer door of, or 0
    [[nodiscard]] std::uint32_t FindDockingDoorBehind(std::uint32_t doorId);
    // The rooms are at the docking doors, or some of their parts may be. False until OnFrame has found the plugin in a new world.
    [[nodiscard]] bool          IsOut() noexcept;
    // The player is in the chamber or on the way. Both vessels have to stay loaded.
    [[nodiscard]] bool          IsInUse();
    // The same, or the player still stands in one of the rooms.
    [[nodiscard]] bool          IsPlayerInside();
    // Whether the game may take the player along as this door shuts.
    [[nodiscard]] bool          MayTakeAlong(const RE::TESObjectREFR& door);

    // The rest is for the game thread, unless it says otherwise. What becomes of the use of a door, which is always kUse for one
    // that is not the airlock's. While it waits, OnFrame uses it again for the player.
    [[nodiscard]] AirlockDoorAnswer OnDoorUse(const RE::TESObjectREFR& door, const RE::TESObjectREFR& activator);
    void                            OnFrame(double nowMs);

    // For any thread. The rooms go back with the next tasks of the game, which it also runs before it moves the player. They
    // stay while the player is in the chamber.
    void PutAwaySoon(const char* reason);

    // For any thread. The ship builder can take the insides of the ship apart, and deletes the parts of a room in there.
    void OnShipChanged();

    // After every save that the game has begun, on the thread that saves
    void OnSaved();

    // For any thread. The world has gone. Afterwards the parts may be anywhere that the loaded save has them, and the plugin may
    // have other IDs. OnFrame sees to both once the player is back in a world.
    void Forget();
}
