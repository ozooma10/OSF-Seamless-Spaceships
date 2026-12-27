#pragma once

// Every place has a look of its own: exposure, contrast, glow and colors. It also has a main light, which is the sun or the
// moon outside. When the player changes cells the game swaps all of it within one frame, which a loading screen hides and an
// open doorway does not. Someone who walks through instead keeps what they had, and it moves over to the new place within
// 0.6 s. The look uses the game's own blend between two kinds of weather. The main light goes out before the new one comes
// up. Ambient light is no part of this and still changes at once.
namespace OSF::Seamless::LightingBlend
{
    [[nodiscard]] bool AreHooksInstalled();

    // The player has just been moved. Continues from the last picture, also when that was still blending.
    void Start();
    void Stop() noexcept;
}
