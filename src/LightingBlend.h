#pragma once

// Every place has a look of its own: exposure, contrast, glow and colors. When the player changes cells the game swaps the
// whole look within one frame, which a loading screen hides and an open doorway does not. Someone who walks through
// instead keeps the look they had, and it moves over to the new one within 0.6 s, using the game's own blend between two
// kinds of weather. Sunlight and ambient light are no part of the look and still change at once.
namespace OSF::Seamless::LightingBlend
{
    // Without the hooks the look changes within one frame, as in the game.
    void InstallHooks();

    // The player has just been moved. Continues from the last picture, also when that was still blending.
    void Start();
    void Stop() noexcept;
}
