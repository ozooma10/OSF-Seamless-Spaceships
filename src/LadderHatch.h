#pragma once

#include "HatchPolicy.h"

#include <cstdint>
#include <optional>

// The ladder hatches of a landed ship's bay. E opens both lids (and climbs right away when auto-climb is on); once open,
// the player can boost or drop through, or press E again to climb the ladder with the game's own climb (LadderClimb), and
// carries on from where they are when the cells change. What fills the shaft is out of the way for as long as the hatch is
// open (HatchChanges). Whenever something here does not work out, the player goes straight to the other side, as they do in
// the game itself. They can also ask for that while the hatch is closed (HatchPrompt).
namespace OSF::Seamless::LadderHatch
{
    [[nodiscard]] bool AreHooksInstalled();

    // For any thread: the state of that door while it is open or moving, whether it is held, and whether somebody else can use it.
    [[nodiscard]] HatchOpenState StateOf(std::uint32_t doorId);
    [[nodiscard]] bool           Holds(std::uint32_t doorId);
    [[nodiscard]] bool           CanOthersPass(std::uint32_t doorId, const RE::TESObjectREFR& other);

    // For any thread too: the open hatch on the player's side, and whether they look at its ladder.
    struct LookedAtHatch
    {
        std::uint32_t handle;
        std::uint32_t otherSide;
        bool          hasPrompt;
    };
    [[nodiscard]] std::optional<LookedAtHatch> LookAtOpenHatch(
        const RE::PlayerCharacter& player, const RE::NiPoint3& viewPos, const RE::NiPoint3& viewDir);

    // The rest is for the game thread, except the last two. False when the game should do what it does with that door.
    [[nodiscard]] bool TryUse(RE::TESObjectREFR& door, RE::PlayerCharacter& player);
    // Where the bay is an airlock, TryUse only starts it. This opens the hatch once the ramp is up.
    [[nodiscard]] bool OpenInAirlock(RE::TESObjectREFR& door, RE::PlayerCharacter& player);
    // The player does not want to go through any more. Once the hatch has shut, the ramp comes down.
    void TurnBack(RE::PlayerCharacter& player);

    void               OnFrame(double nowMs);
    [[nodiscard]] bool IsOpen();
    [[nodiscard]] bool IsPlayerOnTheWay();

    // Once the player is on the other side. isInsideKept: they are outside, and the inside is still loaded, which is now up to
    // the hatch. False when the hatch has shut in the meantime.
    [[nodiscard]] bool OnCrossed(const RE::PlayerCharacter& player, float speedUp, bool isInsideKept);
    void               OnCrossingAbandoned();

    // Before a save, a load, or when the player leaves some other way. Nobody stays in the shaft.
    void SnapShut(const char* reason);

    void OnCellEvict(std::uint32_t cellFormId);
    // The world is going away, and nothing in it may be touched any more.
    void Forget();
}
