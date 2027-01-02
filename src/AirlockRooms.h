#pragma once

#include "DockedAirlockPolicy.h"

#include <cstdint>
#include <optional>

// The rooms of the docked airlock as the optional plugin has them, and the way of their parts from the holding cells to the
// docking doors and back. Everything that moves a part is for the thread that runs the game's task queue.
namespace OSF::Seamless::AirlockRooms
{
    // Once all plugins have loaded. False when this one is not installed.
    bool FindPlugin();
    // For any thread. In the main menu the game can load all plugins again, and then this one's IDs can be those of another.
    void ForgetPlugin() noexcept;

    // For any thread
    [[nodiscard]] bool                       HasPlugin() noexcept;
    [[nodiscard]] bool                       IsPart(std::uint32_t formId) noexcept;  // or anything else of the plugin
    [[nodiscard]] bool                       IsChamber(const RE::TESObjectCELL* cell) noexcept;
    [[nodiscard]] std::uint32_t              GetOuterDoorId(AirlockSide side) noexcept;
    [[nodiscard]] std::optional<AirlockSide> FindOuterDoor(std::uint32_t doorId) noexcept;
    [[nodiscard]] std::optional<AirlockSide> FindInnerDoor(std::uint32_t doorId) noexcept;  // the side it leads to

    // Whether the game has made of the plugin what the airlock needs. Says what is missing.
    [[nodiscard]] bool Check();

    // Every part is where the room stands.
    [[nodiscard]] bool IsAt(const AirlockFrame& room, const RE::TESObjectCELL& cell);
    // And the game has loaded what the player can see and bump into.
    [[nodiscard]] bool IsLoadedAt(const AirlockFrame& room, const RE::TESObjectCELL& cell);

    // All parts or none. The cell need not be loaded.
    [[nodiscard]] bool PutAt(const AirlockFrame& room, RE::TESObjectCELL& cell);
    // From wherever they are, which after a load can be anywhere. The outer door has to be shut. False when a part stays out.
    [[nodiscard]] bool Stow(AirlockSide side);
}
