#pragma once

#include <cstdint>

// The doors of a bay that is held open. They open at once, but only the game's animation does so, and what is drawn follows
// a picture or two later. When the player changes cells the game also puts the doors back to shut, right in front of them.
// So a door whose open look is known keeps it until the game has caught up, and any other one stays hidden that long. One that
// the player walked through before it was all the way open swings on from there.
//
// Open, RememberLook, RememberSwing and OnFrame are for the game thread only.
namespace OSF::Seamless::OpenedDoors
{
    [[nodiscard]] bool AreHooksInstalled();

    [[nodiscard]] bool Open(RE::TESObjectREFR& ref);
    // While it stands open, and before the player crosses. Keeps the first one until the door shuts.
    void RememberLook(RE::TESObjectREFR& ref);
    // Instead, when the player crosses while it still opens. Lasts until it opens again.
    void RememberSwing(RE::TESObjectREFR& ref);
    // For a door that is about to shut, or that nobody holds open any more.
    void Remove(std::uint32_t formId);
    // For a world that is being torn down, where nothing may be touched any more.
    void Forget();
    void OnFrame();
}
