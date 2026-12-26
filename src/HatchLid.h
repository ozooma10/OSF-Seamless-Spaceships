#pragma once

// Engine-free.
namespace OSF::Seamless
{
    // Where a ladder hatch's lid is: how far it has slid out of the way, and how far its latch is turned.
    struct HatchLidPose
    {
        float slideMeters{ 0.0f };
        float latchRad{ 0.0f };
    };

    // One lid on its way open or shut. The game's own clips only start this slide and stop after 16 cm of it.
    class HatchLidMotion
    {
    public:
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

        // Whether an opening lid will have left this much of the hole free by then.
        [[nodiscard]] bool WillBeOpenBy(float slideMeters, float inSec) const noexcept;

    private:
        void                       Start(bool opening, float delaySec) noexcept;
        [[nodiscard]] float        DurationSec() const noexcept;
        [[nodiscard]] HatchLidPose PoseAt(float sec) const noexcept;

        HatchLidPose m_pose{};
        HatchLidPose m_from{};  // where this motion started
        float        m_slideSpeed{ 0.0f };
        float        m_fromSpeed{ 0.0f };
        float        m_sec{ 1.0e6f };  // since this motion started; it has not yet while negative
        bool         m_isOpening{ false };
    };
}
