#pragma once

#include "HatchMath.h"

#include <array>
#include <cstdint>
#include <limits>

// The climbs that Starfield.esm gives every ladder it places in a ship, for a ladder of any height. Engine-free.
namespace OSF::Seamless
{
    struct LadderRoute
    {
        std::uint32_t traversalFormId{ 0u };
        Vec3          start{};
        Vec3          end{};
        float         startHeading{ 0.0f };
        float         endHeading{ 0.0f };
    };

    using LadderRouteSet = std::array<LadderRoute, 12>;

    constexpr float kLadderSideMeters = 1.0f;
    constexpr float kRungMeters = 0.25f;  // fTraversalLadderDistanceBetweenEachRung

    // A ladder that leads up through an opening. All heights are above its foot.
    struct LadderShape
    {
        float height{ 0.0f };           // of the last rung, where the game lets a climber step off
        float undersideMeters{ 0.0f };  // of the opening
        // On the way up a climb is over here already, with the climber still on the rungs.
        float leaveMeters{ std::numeric_limits<float>::infinity() };
    };

    // The game holds a climber at whole rungs from the foot, so a climb ends at the last one that is not above the floor.
    [[nodiscard]] float ComputeLadderHeight(float shaftHeight) noexcept;

    // The one from a landing bay up into the ship.
    [[nodiscard]] LadderShape BuildBayLadder(float shaftHeight) noexcept;

    // For an upright ladder. A climb starts or ends at its foot, or one meter to either side of it at the bottom or top.
    [[nodiscard]] LadderRouteSet BuildLadderRoutes(Vec3 ladderPos, float ladderYaw, float ladderHeight) noexcept;

    // Where a climb puts the player down, worked out as the game does. offsetDir and offsetMeters belong to its animation.
    [[nodiscard]] Vec3 ComputeLadderExit(const LadderRoute& route, Vec3 offsetDir, float offsetMeters) noexcept;

    // The place nearest to `at` from which the game lets somebody climb down: at the height of the top, and not too far from
    // where a climb starts on that side.
    [[nodiscard]] Vec3 ComputeTopStart(Vec3 ladderPos, float ladderYaw, float ladderHeight, Vec3 at) noexcept;

    // Follows somebody through one climb, by where they are from the foot of the ladder.
    class LadderClimbTrack
    {
    public:
        explicit LadderClimbTrack(float ladderHeight) noexcept :
            m_ladderHeight(ladderHeight)
        {}

        // Once a frame. True when the climb has let go of them beside the top. Only the ship has a floor there, so they begin
        // to fall. A climb down starts in the same place, so they must have been on the rungs.
        [[nodiscard]] bool HasSteppedOffAtTop(Vec3 fromFoot) noexcept;

        // Since they were last on the rungs.
        [[nodiscard]] float GetHighest() const noexcept { return m_highest; }

    private:
        float m_ladderHeight;
        float m_highest{ 0.0f };
        bool  m_wasOnRungs{ false };
    };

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
