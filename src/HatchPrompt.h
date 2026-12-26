#pragma once

#include <cstdint>

// A second button on the prompt of the hatches with a ladder, which takes the player to the other side without the climb. It is
// on the jump key, where the game has the second or third choice of other prompts. The hatch then does what it does in a fight.
namespace OSF::Seamless::HatchPrompt
{
    [[nodiscard]] bool AreHooksInstalled();

    // For the game thread, while the player uses that door: whether they did so with the second button.
    [[nodiscard]] bool IsClimbSkipped(std::uint32_t doorId);
}
