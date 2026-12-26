#pragma once

#include "DoorwayMath.h"

#include <array>
#include <cstdint>
#include <optional>

// Engine-free.
namespace OSF::Seamless
{
    // Where a hatch's lid is: how far it has slid out of the way, and how far its latch is turned. A lid on a hinge has swung
    // up by the same share of its way.
    struct HatchLidPose
    {
        float slideMeters{ 0.0f };
        float latchRad{ 0.0f };
    };

    // A place within a model. As in the game, each axis is where a part's own axis ends up.
    struct LidPlace
    {
        std::array<Vec3, 3> axes{ { { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } } };
        Vec3                pos{};
    };

    // Where a mesh piece goes below its node so that the lid moves as one. The node is where the game's own clip has it within
    // the hatch, and so is the hinge of a lid that swings up instead of sliding.
    [[nodiscard]] LidPlace PlaceLidPiece(
        const LidPlace& node, const HatchLidPose& pose, const std::optional<Vec3>& hinge, bool isLatch) noexcept;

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

    // A docking hatch between E and the switch to the other side. The game is ready as soon as its own clip has unlatched the
    // lid. The switch then waits until the lid is out of the way, and until the player is up the ladder if there is one.
    class HatchDeparture
    {
    public:
        enum class Step : std::uint8_t
        {
            kWait = 0,
            kSwitch,
            kGiveUp  // the game never came back to it, or never moved the player
        };

        // The lid may still be closing from an earlier trip.
        explicit HatchDeparture(const HatchLidMotion& lid) noexcept;

        void                                SetGameReady() noexcept { m_isGameReady = true; }
        // They may take as long as they like.
        void                                SetClimbing(bool isClimbing) noexcept { m_isClimbing = isClimbing; }
        [[nodiscard]] Step                  Advance(float dtSec) noexcept;
        [[nodiscard]] bool                  IsSwitching() const noexcept { return m_isSwitching; }
        [[nodiscard]] const HatchLidMotion& Lid() const noexcept { return m_lid; }

    private:
        HatchLidMotion m_lid;
        float          m_waitedSec{ 0.0f };
        bool           m_isGameReady{ false };
        bool           m_isClimbing{ false };
        bool           m_isSwitching{ false };
    };
}
