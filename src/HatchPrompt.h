#pragma once

#include <cstdint>

// Prompt changes for landing-bay ladder hatches: relabels Activate ("Open" / "Climb") to match what E will do, and adds a
// "Jump through" shortcut on the jump key while the hatch is closed so the player can go straight through without opening it.
// Once the hatch is open, Jump stays free for jumping and boosting through the shaft.
namespace OSF::Seamless::HatchPrompt
{
    [[nodiscard]] bool AreHooksInstalled();

    // For the game thread, while the player uses that door: whether they did so with the Jump shortcut.
    [[nodiscard]] bool IsClimbSkipped(std::uint32_t doorId);
}
