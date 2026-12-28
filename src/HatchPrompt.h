#pragma once

#include <cstdint>

// Prompt changes for landing-bay ladder hatches: relabels Activate ("Open" / "Climb") to match what E will do, and adds a
// "Jump through" shortcut on the jump key while the hatch is closed so the player can go straight through without opening it.
// Once the hatch is open, Jump stays free for jumping and boosting through the shaft.
//
// Where the bay is an airlock, hatches and bay doors say so while they wait for the ramp. At a hatch that is open while the
// ramp is up, E climbs, so the reload key turns back and has the ramp come down. It is the way to the cockpit otherwise.
namespace OSF::Seamless::HatchPrompt
{
    [[nodiscard]] bool AreHooksInstalled();

    // For the game thread, while the player uses that door: whether they did so with the Jump shortcut.
    [[nodiscard]] bool IsClimbSkipped(std::uint32_t doorId);

    // For the game thread. Keeps the prompt up to date while the ramp moves.
    void OnFrame();
}
