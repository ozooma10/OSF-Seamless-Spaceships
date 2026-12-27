#pragma once

#include <cstdint>

// The landing ramp of the player's own ship. It is an activator that the game opens and shuts for whoever uses it, but it has
// no name, and what has no name gets no prompt. So the ramps get one while the player is on foot near that ship, and the
// prompt says which way the ramp will go. From a cockpit the name would make a target of every ramp on a wreck in space. The
// ramps of other ships stay out of reach, because boarding encounters wait for theirs to open and shut.
namespace OSF::Seamless::LandingRamp
{
    enum class Kind : std::uint8_t
    {
        kNone = 0,
        kOwn,    // of the player's own ship, which is on the ground
        kBarred  // of another ship, so nobody may use it from here
    };

    [[nodiscard]] bool AreHooksInstalled();

    void OnDataLoaded();
    void OnFrame();

    // With the handle of what the crosshair is on
    [[nodiscard]] Kind Classify(std::uint32_t handle);

    // A shut ramp hangs higher than the crosshair reaches, and somebody right below it would be hit by it. So it can be used
    // from further away. Null when the player's ship is not near, or when the game has no such setting.
    [[nodiscard]] RE::Setting* FindReachToExtend();
    inline constexpr float     kReachMeters = 12.0f;
}
