#pragma once

#include "DoorwayMath.h"

#include <cstdint>
#include <limits>
#include <optional>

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

    // Turns a view a little every frame, as somebody with a mouse would.
    class ViewTurn
    {
    public:
        // By how much to turn it now, given how far it still has to go.
        [[nodiscard]] float Advance(float radiansOff, double nowMs) noexcept;

    private:
        double m_lastMs{ 0.0 };
        float  m_radiansPerSec{ 0.0f };
    };

    // Leads somebody behind a ladder that stands free around it to its front, on the side they are on already. When they do
    // not get through there, they try the other side once. The game would pull them through the ladder instead.
    class WayAroundLadder
    {
    public:
        enum class State : std::uint8_t
        {
            kUnderWay = 0,
            kInFront,
            kBlocked
        };

        // They walk where they look.
        struct Step
        {
            State state{ State::kUnderWay };
            float turnRadians{ 0.0f };
            bool  shouldWalk{ false };
        };

        // Once a frame.
        [[nodiscard]] Step Advance(Vec3 ladderPos, float ladderYaw, Vec3 pos, float viewHeading, double nowMs) noexcept;

        // Where to look next for a view of the climb from behind, and a little from the side they came round. They still look
        // away from the ladder when they get there. Nothing if they were in front from the start.
        [[nodiscard]] std::optional<float> FindClimbHeading(float ladderYaw) const noexcept;

    private:
        void StartOnSide(float side, double nowMs) noexcept;

        ViewTurn m_viewTurn{};
        double   m_startedMs{ 0.0 };
        double   m_closerMs{ 0.0 };
        float    m_leastMeters{ std::numeric_limits<float>::infinity() };  // still to go
        float    m_side{ 0.0f };                                           // 1 is right, and 0 before they have set out
        bool     m_hasChangedSide{ false };
        bool     m_isWalking{ false };
    };
}
