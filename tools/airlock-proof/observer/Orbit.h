#pragma once

#include "EngineBindings.h"

#include <cstdint>

namespace Orbit
{
    struct State
    {
        bool          space{};
        std::uint32_t galaxy{};
        bool          attached{};
    };

    // Steam .244, Address Library v21. CommonLibSF does not expose the scene
    // selector written by 46097 or the GalaxyCell pointer used by 46098.
    [[nodiscard]] inline State Observe()
    {
        static REL::Relocation<std::uint8_t*> selector{ REL::ID(897433) };
        static REL::Relocation<RE::TESObjectCELL**> galaxy{ REL::ID(888029) };
        const auto* cell = *galaxy;
        return { *selector != 0, cell ? cell->GetFormID() : 0u, cell && cell->IsAttached() };
    }
}
