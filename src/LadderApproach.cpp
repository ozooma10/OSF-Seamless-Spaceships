#include "LadderApproach.h"

#include <cmath>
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
}
