#pragma once

#include "BayAirlockPolicy.h"
#include "EngineBindings.h"

#include <cstdint>
#include <optional>

// Uses the ramp of a landing bay as the outer door of an airlock wherever the air outside is unsafe. E on the bay door or
// ladder hatch raises the ramp first, and it comes down again once that door has shut. While the player is sealed in on their
// way aboard, they and the companions with them count as inside one of the game's own airlocks, so whatever goes by those
// works here as well.
//
// The controller opens and shuts a bay door, and LadderHatch a hatch. This only says when.
namespace OSF::Seamless::BayAirlock
{
    // For any thread. The first is about a door that has to wait for the ramp, and the next two also about one that stands open
    // while the ramp is up.
    [[nodiscard]] bool IsRampRising(std::uint32_t doorId);
    [[nodiscard]] bool Holds(std::uint32_t doorId);
    [[nodiscard]] bool IsBusy();
    [[nodiscard]] bool IsSealed();
    [[nodiscard]] bool IsActive();  // until the ramp is down

    // The rest is for the game thread, except the last two.
    struct Passage
    {
        std::uint32_t doorId{ 0 };       // that the player uses
        std::uint32_t otherDoorId{ 0 };  // behind it
        std::uint32_t shipId{ 0 };
        bool          isBoarding{ false };
    };
    // The ramp that can shut the bay now, if there is one. On the way in, companions who stand on it come into the bay.
    [[nodiscard]] std::optional<Engine::BayRamp> PrepareRamp(
        RE::TESObjectREFR& outsideDoor, RE::TESObjectREFR* ship, const RE::PlayerCharacter& player, bool isBoarding);
    void Start(const Passage& passage, const Engine::BayRamp& ramp);

    struct Update
    {
        AirlockCycle::Action action{ AirlockCycle::Action::kNone };  // only what is left to do: kOpenDoor or kGiveUp
        Passage              passage{};
    };
    // A hatch that is open keeps the bay in use by itself.
    [[nodiscard]] Update OnFrame(double nowMs, bool isBayInUse);

    // Before a save, a load, or when the player leaves some other way. Puts the ramp down at once.
    void Abort(const char* reason);
    // A save from the middle of it can still have the player and companions inside.
    void OnLoaded();
    // The world is going away, and nothing in it may be touched any more.
    void Forget();
}
