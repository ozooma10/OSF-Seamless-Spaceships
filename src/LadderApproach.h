#pragma once

// How a player at the foot of a ladder gets to where the game takes them onto it. Engine-free.
namespace OSF::Seamless
{
    // The game takes somebody to the ladder in half a second from however far, which is a leap from two meters away. So they
    // walk the first part of the way.
    class LadderApproach
    {
    public:
        // Once a frame, with how far to the side of where they are heading the ladder is. False once they are close enough,
        // or cannot get closer like this.
        [[nodiscard]] bool ShouldWalk(float metersAway, float radiansOff, double nowMs) noexcept;

    private:
        double m_startedMs{ 0.0 };
        double m_closerMs{ 0.0 };  // when they last got closer
        float  m_closest{ 0.0f };
        bool   m_isStarted{ false };
        bool   m_isOver{ false };
    };
}
