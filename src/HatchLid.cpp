#include "HatchLid.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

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

        // A hinged lid ends up on end.
        constexpr float kSwingRad = 1.5708f;

        // At a docking hatch the game's clip turns the latch, and takes longer over it.
        constexpr float kBehindClipSec = 0.10f;
        // By now the lid has all but stopped. Waiting for the rest would only feel slow.
        constexpr float kOutOfTheWayMeters = 1.45f;
        constexpr float kGiveUpSec = 3.0f;

        [[nodiscard]] float Dot(const Vec3& a, const Vec3& b) noexcept
        {
            return a.x * b.x + a.y * b.y + a.z * b.z;
        }

        // From 0 to 1 with no jolt at either end.
        [[nodiscard]] float Ease(float x) noexcept
        {
            x = std::clamp(x, 0.0f, 1.0f);
            return x * x * x * (10.0f - 15.0f * x + 6.0f * x * x);
        }

        // The same between two places, for a lid that already has some speed.
        [[nodiscard]] float EaseFrom(float from, float speed, float to, float sec, float durationSec) noexcept
        {
            const float x = std::clamp(sec / durationSec, 0.0f, 1.0f);
            const float carried = speed * durationSec * x * (1.0f - x * x * (6.0f - 8.0f * x + 3.0f * x * x));
            return std::clamp(from + (to - from) * Ease(x) + carried, 0.0f, kLidTravelMeters);
        }
    }

    LidPlace PlaceLidPiece(
        const LidPlace& node, const HatchLidPose& pose, const std::optional<Vec3>& hinge, bool isLatch) noexcept
    {
        // Seen from above the latch turns clockwise.
        const float latchRad = isLatch ? pose.latchRad : 0.0f;
        const float latchCos = std::cos(latchRad);
        const float latchSin = std::sin(latchRad);
        const std::array<Vec3, 3> turned{ { { latchCos, -latchSin, 0.0f }, { latchSin, latchCos, 0.0f }, { 0.0f, 0.0f, 1.0f } } };

        // The ladder is at +Y. A sliding lid goes away from it. A hinged one hangs from that side, and its other end goes up.
        const float swingRad = hinge ? kSwingRad * pose.slideMeters / kLidTravelMeters : 0.0f;
        const float swingCos = std::cos(swingRad);
        const float swingSin = std::sin(swingRad);
        const auto  swing = [&](const Vec3& v) noexcept {
            return Vec3{ v.x, v.y * swingCos + v.z * swingSin, v.z * swingCos - v.y * swingSin };
        };
        Vec3 moved{ 0.0f, -pose.slideMeters, 0.0f };
        if (hinge) {
            const Vec3 fromHinge{ node.pos.x - hinge->x, node.pos.y - hinge->y, node.pos.z - hinge->z };
            const Vec3 swung = swing(fromHinge);
            moved = { swung.x - fromHinge.x, swung.y - fromHinge.y, swung.z - fromHinge.z };
        }

        const auto& [nodeX, nodeY, nodeZ] = node.axes;
        const auto toHatch = [&](const Vec3& v) noexcept {
            return Vec3{
                v.x * nodeX.x + v.y * nodeY.x + v.z * nodeZ.x,
                v.x * nodeX.y + v.y * nodeY.y + v.z * nodeZ.y,
                v.x * nodeX.z + v.y * nodeY.z + v.z * nodeZ.z
            };
        };
        const auto toNode = [&](const Vec3& v) noexcept { return Vec3{ Dot(v, nodeX), Dot(v, nodeY), Dot(v, nodeZ) }; };

        LidPlace piece{ .pos = toNode(moved) };
        for (std::size_t i = 0; i < turned.size(); ++i) {
            piece.axes[i] = toNode(swing(toHatch(turned[i])));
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
        m_fromSpeed = wasMoving ? m_slideSpeed : 0.0f;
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
        m_slideSpeed = (next.slideMeters - m_pose.slideMeters) / dtSec;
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

    float HatchLidMotion::DurationSec() const noexcept
    {
        if (!m_isOpening) {
            return kLatchBackStartSec + kLatchBackSec;
        }
        return m_from.slideMeters > 0.0f ? kSlideSec : kSlideStartSec + kSlideSec;
    }

    HatchLidPose HatchLidMotion::PoseAt(float sec) const noexcept
    {
        if (!m_isOpening) {
            return {
                .slideMeters = EaseFrom(m_from.slideMeters, m_fromSpeed, 0.0f, sec, kSlideBackSec),
                .latchRad = m_from.latchRad * (1.0f - Ease((sec - kLatchBackStartSec) / kLatchBackSec))
            };
        }
        const float latchRad = std::lerp(m_from.latchRad, kLatchTurnRad, Ease(sec / kLatchTurnSec));
        if (m_from.slideMeters > 0.0f) {
            return { .slideMeters = EaseFrom(m_from.slideMeters, m_fromSpeed, kLidTravelMeters, sec, kSlideSec), .latchRad = latchRad };
        }
        return {
            .slideMeters = kSealMeters * Ease((sec - kSealStartSec) / kSealSec) +
                           (kLidTravelMeters - kSealMeters) * Ease((sec - kSlideStartSec) / kSlideSec),
            .latchRad = latchRad
        };
    }

    HatchDeparture::HatchDeparture(const HatchLidMotion& lid) noexcept :
        m_lid(lid)
    {
        m_lid.Open(kBehindClipSec);
    }

    HatchDeparture::Step HatchDeparture::Advance(float dtSec) noexcept
    {
        m_lid.Advance(dtSec);
        if (m_isClimbing) {
            m_waitedSec = 0.0f;
            return Step::kWait;
        }
        m_waitedSec += dtSec;
        if (!m_isSwitching && m_isGameReady && m_lid.WillBeOpenBy(kOutOfTheWayMeters, 0.0f)) {
            m_isSwitching = true;
            m_waitedSec = 0.0f;
            return Step::kSwitch;
        }
        return m_waitedSec > kGiveUpSec ? Step::kGiveUp : Step::kWait;
    }
}
