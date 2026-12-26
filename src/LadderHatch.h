#pragma once

#include <cstdint>
#include <optional>

// The ladder hatches of a landed ship's bay. E opens both lids and has the player climb the ladder between them with the
// game's own climb (LadderClimb), and the player carries on from where they are when the cells change. What fills the shaft
// is out of the way for as long as the hatch is open (HatchChanges). Whenever something here does not work out, the player
// goes straight to the other side, as they do in the game itself. They can also ask for that (HatchPrompt).
namespace OSF::Seamless::LadderHatch
{
    [[nodiscard]] bool AreHooksInstalled();

    // For any thread: whether that door is one of the two while they are open, and whether somebody else can use it then.
    [[nodiscard]] bool Holds(std::uint32_t doorId);
    [[nodiscard]] bool CanOthersPass(std::uint32_t doorId, const RE::TESObjectREFR& other);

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
