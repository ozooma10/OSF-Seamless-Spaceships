#include "LadderRoutes.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace OSF::Seamless
{
    namespace
    {
        constexpr float kExitLiftMeters = 0.1f;  // fTraversalLadderEndLocationOffset
        constexpr float kStartReachMeters = 1.8f;  // the game allows 2, fTraversalActivateHorizontalDistance

        constexpr float kToRungs = 0.0f;
        constexpr float kToRight = std::numbers::pi_v<float> / 2.0f;
        constexpr float kFromRungs = std::numbers::pi_v<float>;
        constexpr float kToLeft = 3.0f * std::numbers::pi_v<float> / 2.0f;

        // From the foot of a ladder that is 1 high.
        constexpr Vec3 kFoot{};
        constexpr Vec3 kLeft{ -kLadderSideMeters, 0.0f, 0.0f };
        constexpr Vec3 kRight{ kLadderSideMeters, 0.0f, 0.0f };
        constexpr Vec3 kTopLeft{ -kLadderSideMeters, 0.0f, 1.0f };
        constexpr Vec3 kTopRight{ kLadderSideMeters, 0.0f, 1.0f };

        constexpr LadderRouteSet kRoutes{ {
            { 0x0001BD0Fu, kFoot, kTopLeft, kToRungs, kToLeft },
            { 0x0001BD03u, kTopLeft, kFoot, kToRight, kFromRungs },
            { 0x0001BD0Eu, kFoot, kTopRight, kToRungs, kToRight },
            { 0x0001BD0Au, kTopRight, kFoot, kToLeft, kFromRungs },
            { 0x0001BCFFu, kLeft, kTopLeft, kToRight, kToLeft },
            { 0x0001BD01u, kLeft, kTopRight, kToRight, kToRight },
            { 0x0001BD00u, kTopLeft, kLeft, kToRight, kToLeft },
            { 0x0001BD02u, kTopLeft, kRight, kToRight, kToRight },
            { 0x0001BD07u, kRight, kTopLeft, kToLeft, kToLeft },
            { 0x0001BD06u, kRight, kTopRight, kToLeft, kToRight },
            { 0x0001BD09u, kTopRight, kLeft, kToLeft, kToLeft },
            { 0x0001BD08u, kTopRight, kRight, kToLeft, kToRight },
        } };

        [[nodiscard]] Vec3 PlaceOnLadder(Vec3 ladderPos, float ladderYaw, float ladderHeight, const Vec3& point) noexcept
        {
            return PlaceFrom(ladderPos, ladderYaw, Vec3{ point.x, point.y, point.z * ladderHeight });
        }
    }

    float ComputeLadderHeight(float shaftHeight) noexcept
    {
        constexpr float kToleranceMeters = 0.02f;
        return std::floor((shaftHeight + kToleranceMeters) / kRungMeters) * kRungMeters;
    }

    LadderShape BuildBayLadder(float shaftHeight) noexcept
    {
        constexpr float kUndersideMeters = 2.95f;
        return { .height = ComputeLadderHeight(shaftHeight), .undersideMeters = kUndersideMeters };
    }

    LadderRouteSet BuildLadderRoutes(Vec3 ladderPos, float ladderYaw, float ladderHeight) noexcept
    {
        auto routes = kRoutes;
        for (auto& route : routes) {
            route.start = PlaceOnLadder(ladderPos, ladderYaw, ladderHeight, route.start);
            route.end = PlaceOnLadder(ladderPos, ladderYaw, ladderHeight, route.end);
            route.startHeading = WrapAngle2Pi(route.startHeading + ladderYaw);
            route.endHeading = WrapAngle2Pi(route.endHeading + ladderYaw);
        }
        return routes;
    }

    Vec3 ComputeLadderExit(const LadderRoute& route, Vec3 offsetDir, float offsetMeters) noexcept
    {
        const Vec3 offset{ offsetDir.x * offsetMeters, offsetDir.y * offsetMeters, offsetDir.z * offsetMeters };
        Vec3       exit = PlaceFrom(route.end, route.startHeading, offset);
        const float down = route.start.z - route.end.z;
        exit.z -= down > 0.0f ? kExitLiftMeters : (down < 0.0f ? -kExitLiftMeters : 0.0f);
        return exit;
    }

    Vec3 ComputeTopStart(Vec3 ladderPos, float ladderYaw, float ladderHeight, Vec3 at) noexcept
    {
        const auto distanceTo = [&](const Vec3& start) { return std::hypot(at.x - start.x, at.y - start.y); };
        const Vec3 left = PlaceOnLadder(ladderPos, ladderYaw, ladderHeight, kTopLeft);
        const Vec3 right = PlaceOnLadder(ladderPos, ladderYaw, ladderHeight, kTopRight);
        const Vec3 start = distanceTo(left) <= distanceTo(right) ? left : right;
        const float distance = distanceTo(start);
        const float share = distance > kStartReachMeters ? kStartReachMeters / distance : 1.0f;
        return Vec3{ start.x + (at.x - start.x) * share, start.y + (at.y - start.y) * share, start.z };
    }

    bool LadderClimbTrack::HasSteppedOffAtTop(Vec3 fromFoot) noexcept
    {
        constexpr float kOnRungsMeters = 0.3f;
        constexpr float kNearTopMeters = 0.3f;
        constexpr float kNearSideMeters = 0.8f * kLadderSideMeters;
        constexpr float kFallMeters = 0.01f;
        const float     aside = std::hypot(fromFoot.x, fromFoot.y);
        if (aside <= kOnRungsMeters) {
            m_wasOnRungs = true;
            m_highest = fromFoot.z;
            return false;
        }
        m_highest = std::max(m_highest, fromFoot.z);
        return m_wasOnRungs && fromFoot.z >= m_ladderHeight - kNearTopMeters && aside >= kNearSideMeters &&
               m_highest - fromFoot.z >= kFallMeters;
    }

    bool LadderApproach::ShouldWalk(float metersAway, float radiansOff, double nowMs) noexcept
    {
        constexpr float  kCloseMeters = 1.2f;  // they take another step or so before they stand still
        constexpr float  kAheadRadians = 0.6f;
        constexpr float  kProgressMeters = 0.02f;
        constexpr double kStuckMs = 250.0;
        constexpr double kLongestMs = 900.0;
        if (!std::exchange(m_isStarted, true)) {
            m_startedMs = nowMs;
            m_closerMs = nowMs;
            m_closest = metersAway;
        }
        if (metersAway < m_closest - kProgressMeters) {
            m_closest = metersAway;
            m_closerMs = nowMs;
        }
        m_isOver = m_isOver || metersAway <= kCloseMeters || std::fabs(radiansOff) > kAheadRadians || nowMs - m_closerMs > kStuckMs ||
                   nowMs - m_startedMs > kLongestMs;
        return !m_isOver;
    }
}
