#pragma once

#include "DoorwayMath.h"

#include <cstdint>

// The landing ramp of the player's own ship. It is an activator that the game opens and shuts for whoever uses it, but it has
// no name, and what has no name gets no prompt. So the ramps get one here, and the prompt says which way the ramp will go. The
// ramps of other ships stay out of reach, because boarding encounters wait for theirs to open and shut.
namespace OSF::Seamless::LandingRamp
{
    [[nodiscard]] bool AreHooksInstalled();

    void OnDataLoaded();
    // For the game thread
    void OnFrame(double nowMs);
    // The world is going away.
    void Forget();

    // For any thread, with the handle of what the crosshair is on
    [[nodiscard]] bool IsUsable(std::uint32_t handle);
    // The ramp of another ship, or of the player's own when it is not on the ground.
    [[nodiscard]] bool IsOffLimits(std::uint32_t handle);

    // A shut ramp hangs higher than the crosshair reaches, and somebody right below it would be hit by it. So it can be used
    // from further away. Null when the player looks elsewhere, or when the game has no such setting.
    [[nodiscard]] RE::Setting* FindReachToExtend(Vec3 viewPos, Vec3 viewDir);
    inline constexpr float     kReachMeters = 12.0f;
}
