#include "HatchLid.h"

#include <algorithm>
#include <cmath>

namespace OSF::Seamless
{
    namespace
    {
        // The lid is 1.55 m wide, so this takes it just past the edge of the hole.
        constexpr float kLidTravelMeters = 1.57f;
        constexpr float kLatchTurnRad = 1.396f;

        // Opening: the latch turns, the seal cracks, and then the lid slides away.
        constexpr float kLatchTurnSec = 0.36f;
        constexpr float kSealMeters = 0.05f;
        constexpr float kSealStartSec = 0.10f;
        constexpr float kSealSec = 0.28f;
        constexpr float kSlideStartSec = 0.30f;
        constexpr float kSlideSec = 0.80f;

        // Closing: the lid slides back, and the latch turns as it comes home.
        constexpr float kSlideBackSec = 0.85f;
        constexpr float kLatchBackStartSec = 0.73f;
        constexpr float kLatchBackSec = 0.30f;

        // A lid that rises does so as the seal cracks, and sinks once it is back. On its way up or down it has only 1 cm to the
        // side, so it hardly slides then.
        constexpr float kRiseStartSec = 0.10f;
        constexpr float kRiseSec = 0.40f;
        constexpr float kSlideAfterRiseSec = 0.42f;
        constexpr float kRisenShare = 0.985f;  // from here on it is above the ceiling and can slide at once
        constexpr float kSinkAfterSlideSec = 0.76f;
        constexpr float kLatchAfterSinkSec = 0.28f;

        // From 0 to 1 with no jolt at either end.
        [[nodiscard]] float Ease(float x) noexcept
        {
            x = std::clamp(x, 0.0f, 1.0f);
            return x * x * x * (10.0f - 15.0f * x + 6.0f * x * x);
        }

        // The same between two places, for a lid that already has some speed. It never leaves its rails.
        [[nodiscard]] float EaseFrom(float from, float speed, float to, float sec, float durationSec, float railMeters) noexcept
        {
            const float x = std::clamp(sec / durationSec, 0.0f, 1.0f);
            const float carried = speed * durationSec * x * (1.0f - x * x * (6.0f - 8.0f * x + 3.0f * x * x));
            return std::clamp(from + (to - from) * Ease(x) + carried, 0.0f, railMeters);
        }
    }

    LidPlace PlaceLidPiece(const HatchLidPose& pose, bool isLatch) noexcept
    {
        // The lid slides away from the ladder at +Y. Only the latch turns clockwise as seen from above.
        LidPlace piece{ .pos = { 0.0f, -pose.slideMeters, pose.riseMeters } };
        if (isLatch) {
            const float c = std::cos(pose.latchRad);
            const float s = std::sin(pose.latchRad);
            piece.axes[0] = { c, -s, 0.0f };
            piece.axes[1] = { s, c, 0.0f };
        }
        return piece;
    }

    void HatchLidMotion::Open(float delaySec) noexcept
    {
        Start(true, delaySec);
    }

    void HatchLidMotion::Close(float delaySec) noexcept
    {
        Start(false, delaySec);
    }

    void HatchLidMotion::Start(bool opening, float delaySec) noexcept
    {
        if (opening == m_isOpening) {
            return;
        }
        const bool wasMoving = IsMoving() && m_sec > 0.0f;
        m_from = m_pose;
        m_fromSpeed = wasMoving ? m_speed : Speed{};
        m_sec = wasMoving ? 0.0f : -delaySec;
        m_isOpening = opening;
    }

    void HatchLidMotion::Advance(float dtSec) noexcept
    {
        if (!IsMoving() || !(dtSec > 0.0f)) {
            return;
        }
        m_sec += dtSec;
        const auto next = PoseAt(m_sec);
        m_speed = { (next.slideMeters - m_pose.slideMeters) / dtSec, (next.riseMeters - m_pose.riseMeters) / dtSec };
        m_pose = next;
    }

    float HatchLidMotion::OpenShare() const noexcept
    {
        return m_pose.slideMeters / kLidTravelMeters;
    }

    bool HatchLidMotion::WillBeOpenBy(float slideMeters, float inSec) const noexcept
    {
        return m_isOpening && PoseAt(m_sec + inSec).slideMeters >= slideMeters;
    }

    float HatchLidMotion::SlideStartSec() const noexcept
    {
        if (Rises()) {
            return m_from.riseMeters < kRisenShare * m_fullRise ? kSlideAfterRiseSec : 0.0f;
        }
        return m_from.slideMeters > 0.0f ? 0.0f : kSlideStartSec;
    }

    float HatchLidMotion::SinkStartSec() const noexcept
    {
        return m_from.slideMeters > 0.0f ? kSinkAfterSlideSec : 0.0f;
    }

    float HatchLidMotion::LatchBackStartSec() const noexcept
    {
        return Rises() ? SinkStartSec() + kLatchAfterSinkSec : kLatchBackStartSec;
    }

    float HatchLidMotion::DurationSec() const noexcept
    {
        return m_isOpening ? SlideStartSec() + kSlideSec : LatchBackStartSec() + kLatchBackSec;
    }

    HatchLidPose HatchLidMotion::PoseAt(float sec) const noexcept
    {
        return m_isOpening ? OpeningPoseAt(sec) : ClosingPoseAt(sec);
    }

    HatchLidPose HatchLidMotion::OpeningPoseAt(float sec) const noexcept
    {
        HatchLidPose pose{ .latchRad = std::lerp(m_from.latchRad, kLatchTurnRad, Ease(sec / kLatchTurnSec)) };
        const float  slideStartSec = SlideStartSec();
        if (Rises() || m_from.slideMeters > 0.0f) {
            const float speed = slideStartSec > 0.0f ? 0.0f : m_fromSpeed.slide;
            pose.slideMeters = EaseFrom(m_from.slideMeters, speed, kLidTravelMeters, sec - slideStartSec, kSlideSec, kLidTravelMeters);
        } else {
            pose.slideMeters = kSealMeters * Ease((sec - kSealStartSec) / kSealSec) +
                               (kLidTravelMeters - kSealMeters) * Ease((sec - slideStartSec) / kSlideSec);
        }
        const float riseStartSec = m_from.riseMeters > 0.0f ? 0.0f : kRiseStartSec;
        pose.riseMeters = EaseFrom(m_from.riseMeters, m_fromSpeed.rise, m_fullRise, sec - riseStartSec, kRiseSec, m_fullRise);
        return pose;
    }

    HatchLidPose HatchLidMotion::ClosingPoseAt(float sec) const noexcept
    {
        const float sinkStartSec = SinkStartSec();
        const float sinkSpeed = sinkStartSec > 0.0f ? 0.0f : m_fromSpeed.rise;
        return {
            .slideMeters = EaseFrom(m_from.slideMeters, m_fromSpeed.slide, 0.0f, sec, kSlideBackSec, kLidTravelMeters),
            .riseMeters = EaseFrom(m_from.riseMeters, sinkSpeed, 0.0f, sec - sinkStartSec, kRiseSec, m_fullRise),
            .latchRad = m_from.latchRad * (1.0f - Ease((sec - LatchBackStartSec()) / kLatchBackSec))
        };
    }
}
