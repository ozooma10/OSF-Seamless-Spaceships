#pragma once

// The two moves of the docked airlock: from one vessel into the chamber, and out of it into the other. The game makes both by
// itself and without a loading screen, for doors with a transitionCell. It only does so between ordinary places, though. Around
// docked vessels it forgets where the vessels are and which star system they are in, and this keeps both.
namespace OSF::Seamless::DockedCrossing
{
    [[nodiscard]] bool AreHooksInstalled();

    // Whether the game can take the player from the vessel they are in through the chamber without losing the dock.
    [[nodiscard]] bool CanStart(RE::PlayerCharacter& player);

    // Between the press on a door and the end of the move. For any thread.
    [[nodiscard]] bool IsPending();

    void OnFrame(double nowMs);

    // Before the game puts the player into an interior. The bool is whether the space around the vessels has just loaded again.
    void OnSwitchCell(bool isOrbitNew);

    // The world has gone, with everything that was kept.
    void Forget();

    // The game's move of the player, if it is one of these two.
    class Move
    {
    public:
        // isShipMove for one of the mod's own, which looks after the loading flags by itself
        Move(RE::PlayerCharacter* player, bool isShipMove);

        [[nodiscard]] explicit operator bool() const noexcept { return m_isOurs; }
        // The game can refuse, as while a message box is open. It asks again every frame then.
        void Finish(bool isMoved);

    private:
        bool m_isOurs{ false };
    };
}
