#include "LadderApproach.h"

#include "HatchMath.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace OSF::Seamless
{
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

    float ViewTurn::Advance(float radiansOff, double nowMs) noexcept
    {
        constexpr double kLongestFrameMs = 50.0;
        constexpr float  kPerSecond = 4.0f;  // of the way that is left
        constexpr float  kFastest = 3.5f;    // radians a second
        constexpr float  kSpeedUp = 15.0f;   // radians a second, every second
        const auto       passedSec = static_cast<float>(std::min(nowMs - std::exchange(m_lastMs, nowMs), kLongestFrameMs) / 1000.0);
        const float      wanted = std::clamp(radiansOff * kPerSecond, -kFastest, kFastest);
        m_radiansPerSec += std::clamp(wanted - m_radiansPerSec, -kSpeedUp * passedSec, kSpeedUp * passedSec);
        return m_radiansPerSec * passedSec;
    }

    WayAroundLadder::Step WayAroundLadder::Advance(
        Vec3 ladderPos, float ladderYaw, Vec3 pos, float viewHeading, double nowMs) noexcept
    {
        constexpr float  kPlayerMeters = 0.40f;  // the player's radius and a little more
        constexpr float  kAsideMeters = kLadderHalfWidthMeters + kPlayerMeters + 0.15f;
        constexpr float  kBehindMeters = kLadderFarthestMeters + kPlayerMeters + 0.05f;
        constexpr float  kLookAheadMeters = 1.0f;  // along the way, which rounds the corner
        constexpr float  kSetOutRadians = 0.5f;
        constexpr float  kKeepGoingRadians = 1.2f;
        constexpr float  kProgressMeters = 0.02f;
        constexpr double kStuckMs = 400.0;
        constexpr double kLongestMs = 4000.0;
        if (IsInFrontOfLadder(ladderPos, ladderYaw, pos)) {
            return { .state = State::kInFront };
        }
        const Vec2  ahead = YawToForward2D(ladderYaw);
        const Vec2  offset{ pos.x - ladderPos.x, pos.y - ladderPos.y };
        const float metersRight = offset.x * ahead.y - offset.y * ahead.x;
        const float metersAhead = offset.x * ahead.x + offset.y * ahead.y;
        if (m_side == 0.0f) {
            m_startedMs = nowMs;
            StartOnSide(metersRight < 0.0f ? -1.0f : 1.0f, nowMs);
        }

        // First to its back corner, then past its side.
        const bool  isPastCorner = metersRight * m_side >= kLadderHalfWidthMeters + kPlayerMeters;
        const float wayRight = m_side * kAsideMeters - metersRight;
        const float metersToCorner = isPastCorner ? 0.0f : std::hypot(wayRight, kBehindMeters - metersAhead);
        const float metersLeft = isPastCorner ? std::hypot(wayRight, metersAhead) : metersToCorner + kBehindMeters;
        const float wayAhead = (isPastCorner ? 0.0f : kBehindMeters - std::max(kLookAheadMeters - metersToCorner, 0.0f)) - metersAhead;
        const float radiansOff = WrapAnglePi(std::atan2(wayRight, wayAhead) + ladderYaw - viewHeading);
        m_isWalking = std::fabs(radiansOff) <= (m_isWalking ? kKeepGoingRadians : kSetOutRadians);
        if (!m_isWalking || metersLeft < m_leastMeters - kProgressMeters) {
            m_leastMeters = std::min(m_leastMeters, metersLeft);
            m_closerMs = nowMs;
        }
        if (nowMs - m_startedMs > kLongestMs) {
            return { .state = State::kBlocked };
        }
        if (nowMs - m_closerMs > kStuckMs) {
            if (std::exchange(m_hasChangedSide, true)) {
                return { .state = State::kBlocked };
            }
            StartOnSide(-m_side, nowMs);
        }
        return { .turnRadians = m_viewTurn.Advance(radiansOff, nowMs), .shouldWalk = m_isWalking };
    }

    std::optional<float> WayAroundLadder::FindClimbHeading(float ladderYaw) const noexcept
    {
        constexpr float kFromSideRadians = std::numbers::pi_v<float> / 4.0f;
        return m_side == 0.0f ? std::nullopt : std::optional{ WrapAngle2Pi(ladderYaw - m_side * kFromSideRadians) };
    }

    void WayAroundLadder::StartOnSide(float side, double nowMs) noexcept
    {
        m_side = side;
        m_closerMs = nowMs;
        m_leastMeters = std::numeric_limits<float>::infinity();
    }
}
