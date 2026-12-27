#pragma once

#include "DoorwayMath.h"

#include <optional>

// When the player changes cells the game puts everyone who follows them right behind them. In a doorway there is no floor
// behind the player, so a companion ends up in the same spot, and the next picture is taken from inside them. A loading
// screen hides that. When the player walks through, companions stay behind instead and come in a moment later, once there
// is room for them and the camera looks elsewhere. The game still decides who follows, at the same moment as ever. Whoever
// is with the player by then stays where they are, because a quest may have put them there.
namespace OSF::Seamless::CompanionArrival
{
    [[nodiscard]] bool AreHooksInstalled();

    // Around the game's PositionPlayer call. Everything here except Forget is for the game thread only.
    class Scope
    {
    public:
        // The entrance is that of a ladder hatch. In a bay it is where the player ends up.
        explicit Scope(bool walksThrough, const std::optional<CompanionEntrance>& entrance = std::nullopt);
        ~Scope();

        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        std::optional<CompanionEntrance> m_entrance;
    };

    [[nodiscard]] bool IsWaiting() noexcept;

    // For every frame the player is on foot.
    void OnFrame(double nowMs);
    // A save has to have them where the player is.
    void BringInNow();
    // The game moves the player itself or leaves this world, so nobody is waiting any more.
    void Forget() noexcept;
}
