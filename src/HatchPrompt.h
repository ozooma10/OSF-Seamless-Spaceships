#pragma once

#include <cstdint>
#include <string_view>

// Prompt changes for landing bays, so that they match what E will do.
//
// Walk-in doors say "Close" while they stand open, and have no button where E does nothing, such as in the doorway.
//
// Ladder hatches say "Open" or "Climb", and have a "Jump through" shortcut on the jump key while they are closed, so the player
// can go straight through. Once the hatch is open, Jump stays free for jumping and boosting through the shaft.
//
// Where the bay is an airlock, hatches and bay doors say so while they wait for the ramp. At a hatch that is open while the
// ramp is up, E climbs, so the reload key turns back and has the ramp come down. It is the way to the cockpit otherwise.
namespace OSF::Seamless::HatchPrompt
{
    [[nodiscard]] bool AreHooksInstalled();

    // The game's language, such as "de". The buttons are in English until then, and in languages that PromptText.h lacks.
    void UseLanguage(std::string_view code);

    // For the game thread, while the player uses that door: whether they did so with the Jump shortcut.
    [[nodiscard]] bool IsClimbSkipped(std::uint32_t doorId);

    // For the game thread. Keeps the prompt up to date while a bay is open or its ramp moves.
    void OnFrame();
}
