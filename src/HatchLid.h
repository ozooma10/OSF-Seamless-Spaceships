#pragma once

#include "DoorwayMath.h"

#include <array>

// Engine-free.
namespace OSF::Seamless
{
    // How far the lid has slid and risen, and how far its latch has turned.
    struct HatchLidPose
    {
        float slideMeters{ 0.0f };
        float riseMeters{ 0.0f };
        float latchRad{ 0.0f };
    };

    // A place within a model. As in the game, each axis is where a part's own axis ends up.
    struct LidPlace
    {
        std::array<Vec3, 3> axes{ { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } } };
        Vec3                pos{};
    };

    // Where a mesh piece goes below its node so that the lid moves as one.
    [[nodiscard]] LidPlace PlaceLidPiece(const HatchLidPose& pose, bool isLatch) noexcept;

    // One lid on its way open or shut. The game's own clips only start this slide and stop after 16 cm of it.
    class HatchLidMotion
    {
    public:
        HatchLidMotion() = default;
        // A lid that hangs below the ceiling around it goes up this far first, so that it slides out of sight.
        explicit HatchLidMotion(float riseMeters) noexcept :
            m_fullRise(riseMeters)
        {}

        // Both carry on smoothly from wherever the lid is. The delay only applies to a lid at rest.
        void Open(float delaySec = 0.0f) noexcept;
        void Close(float delaySec = 0.0f) noexcept;
        void Advance(float dtSec) noexcept;

        [[nodiscard]] const HatchLidPose& Pose() const noexcept { return m_pose; }
        [[nodiscard]] float               OpenShare() const noexcept;  // 1 when it is all the way open
        [[nodiscard]] bool                IsMoving() const noexcept { return m_sec < DurationSec(); }
        [[nodiscard]] bool                IsOpening() const noexcept { return m_isOpening; }
        [[nodiscard]] bool                IsOpen() const noexcept { return m_isOpening && !IsMoving(); }
        [[nodiscard]] bool                IsClosed() const noexcept { return !m_isOpening && !IsMoving(); }
        [[nodiscard]] bool                Rises() const noexcept { return m_fullRise > 0.0f; }

        // Whether an opening lid will have left this much of the hole free by then.
        [[nodiscard]] bool WillBeOpenBy(float slideMeters, float inSec) const noexcept;

    private:
        struct Speed
        {
            float slide{ 0.0f };
            float rise{ 0.0f };
        };

        void                       Start(bool opening, float delaySec) noexcept;
        [[nodiscard]] float        SlideStartSec() const noexcept;  // opening
        [[nodiscard]] float        SinkStartSec() const noexcept;   // closing
        [[nodiscard]] float        LatchBackStartSec() const noexcept;
        [[nodiscard]] float        DurationSec() const noexcept;
        [[nodiscard]] HatchLidPose PoseAt(float sec) const noexcept;
        [[nodiscard]] HatchLidPose OpeningPoseAt(float sec) const noexcept;
        [[nodiscard]] HatchLidPose ClosingPoseAt(float sec) const noexcept;

        float        m_fullRise{ 0.0f };
        HatchLidPose m_pose{};
        HatchLidPose m_from{};  // where this motion started
        Speed        m_speed{};
        Speed        m_fromSpeed{};
        float        m_sec{ 1.0e6f };  // since this motion started; it has not yet while negative
        bool         m_isOpening{ false };
    };
}
