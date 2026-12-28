#pragma once

#include "DoorwayMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

// A walk-in landing bay as an airlock, as far as that needs no game. The ramp is the outer door and the bay door is the
// inner one, and only one of them is open at a time. BayAirlock does the rest.
namespace OSF::Seamless
{
    // The ramp of a bay and where it is, as seen from the bay's outside door. Mods build bays of their own around the same
    // doors, so a ramp in any other place is not the one that shuts this bay.
    struct BayRampSpec
    {
        std::uint32_t outsideDoorBaseFormId;
        std::uint32_t rampBaseFormId;
        float         metersToRamp;   // to where the ramp has its origin
        float         metersToHinge;  // the floor of the bay up to there does not move
    };

    inline constexpr auto kBayRamps = std::to_array<BayRampSpec>({
        // Taiyo Ship Bed 200, fore and aft
        {
            0x001721E1u,  // ShpGenIntPerSmWallMid_ExLg_LandingBayDoor01_LoadExterior
            0x0013FA3Au,  // SMOD_Bay_Taiyo_ShipBed-200_Ramp
            3.61f, 4.34f },
        // Stroud Stability Pro, port and starboard
        {
            0x0016C025u,  // ShpGenIntPerSmWallMid_ExSm_LandingBayDoor01_LoadExterior
            0x0013FA49u,  // SMOD_Bay_Stroud_StabilityPro_Ramp
            4.00f, 4.64f },
    });

    [[nodiscard]] constexpr const BayRampSpec* FindBayRampSpec(std::uint32_t outsideDoorBaseFormId) noexcept
    {
        const auto found = std::ranges::find(kBayRamps, outsideDoorBaseFormId, &BayRampSpec::outsideDoorBaseFormId);
        return found != kBayRamps.end() ? &*found : nullptr;
    }

    [[nodiscard]] constexpr bool IsBayRamp(std::uint32_t baseFormId) noexcept
    {
        return std::ranges::contains(kBayRamps, baseFormId, &BayRampSpec::rampBaseFormId);
    }

    [[nodiscard]] inline bool IsRampOfBay(
        const BayRampSpec& spec, std::uint32_t baseFormId, const Vec3& doorPos, const Vec3& rampPos) noexcept
    {
        constexpr float kToleranceMeters = 0.25f;
        const float     meters = std::hypot(rampPos.x - doorPos.x, rampPos.y - doorPos.y, rampPos.z - doorPos.z);
        return baseFormId == spec.rampBaseFormId && std::fabs(meters - spec.metersToRamp) <= kToleranceMeters;
    }

    // The floor of a bay as seen from its outside door. On it, x is how far to the side something is and y how far out.
    class BayFloor
    {
    public:
        BayFloor(const Vec3& doorPos, const Vec3& rampPos) noexcept
            : m_door(doorPos)
        {
            const float x = rampPos.x - doorPos.x;
            const float y = rampPos.y - doorPos.y;
            if (const float length = std::hypot(x, y); length > 0.0f) {
                m_outward = { x / length, y / length };
            }
        }

        [[nodiscard]] Vec2 Find(const Vec3& pos) const noexcept
        {
            const float x = pos.x - m_door.x;
            const float y = pos.y - m_door.y;
            return { x * m_outward.y - y * m_outward.x, x * m_outward.x + y * m_outward.y };
        }

        [[nodiscard]] Vec3 At(Vec2 spot) const noexcept
        {
            return { m_door.x + spot.x * m_outward.y + spot.y * m_outward.x, m_door.y - spot.x * m_outward.x + spot.y * m_outward.y, m_door.z };
        }

    private:
        Vec3 m_door{};
        Vec2 m_outward{};
    };

    // Whether someone stands where the ramp moves, or right at its foot.
    [[nodiscard]] inline bool IsOnBayRamp(
        const BayRampSpec& spec, const Vec3& doorPos, const Vec3& rampPos, const Vec3& pos) noexcept
    {
        constexpr float kFootMeters = 0.3f;
        constexpr float kLongestMeters = 6.5f;
        constexpr float kHalfWidthMeters = 2.0f;
        constexpr float kHeightMeters = 5.0f;

        const auto [side, out] = BayFloor{ doorPos, rampPos }.Find(pos);
        return std::fabs(pos.z - doorPos.z) <= kHeightMeters && out > spec.metersToHinge - kFootMeters &&
               out < spec.metersToHinge + kLongestMeters && std::fabs(side) < kHalfWidthMeters;
    }

    // Straight in from there to where the floor does not move, but not to where the player stands.
    [[nodiscard]] inline Vec3 FindWayOffBayRamp(
        const BayRampSpec& spec, const Vec3& doorPos, const Vec3& rampPos, const Vec3& pos, const Vec3& playerPos) noexcept
    {
        constexpr float kFromHingeMeters = 0.6f;
        constexpr float kFromMiddleMeters = 0.9f;  // the sides of the bay are not flat
        constexpr float kFromPlayerMeters = 1.2f;

        const BayFloor floor{ doorPos, rampPos };
        const Vec2     player = floor.Find(playerPos);
        Vec2           spot{ std::clamp(floor.Find(pos).x, -kFromMiddleMeters, kFromMiddleMeters), spec.metersToHinge - kFromHingeMeters };
        if (std::hypot(spot.x - player.x, spot.y - player.y) < kFromPlayerMeters) {
            spot.x = player.x + (player.x > 0.0f ? -kFromPlayerMeters : kFromPlayerMeters);
        }
        return floor.At(spot);
    }

    // After a crossing the door shuts behind the player, as there is no use for the ramp before that. In third person the
    // camera can stay in the doorway for as long as they look away from it, and then it does not count any more.
    [[nodiscard]] constexpr bool ShouldShutAirlockDoor(bool isPlayerClear, bool isCameraClear, double elapsedMs) noexcept
    {
        constexpr double kShortestMs = 1200.0;
        constexpr double kCameraMs = 4000.0;
        return isPlayerClear && elapsedMs >= (isCameraClear ? kShortestMs : kCameraMs);
    }

    // From the press on the bay door until the ramp is down again. The ramp may never lock anyone in or out: when it does not
    // move, the door opens without it, and in the end it always comes down.
    class AirlockCycle
    {
    public:
        enum class Phase : std::uint8_t
        {
            kIdle,
            kRaising,    // the door stays shut
            kDoorInUse,  // the ramp stays up
            kLowering
        };

        enum class Action : std::uint8_t
        {
            kNone,
            kRaiseRamp,
            kOpenDoor,
            kGiveUp,  // the player has left, so the door stays shut
            kLowerRamp,
            kDropRamp  // without the animation, which did not work
        };

        struct Input
        {
            DoorOpenState ramp{ DoorOpenState::kNone };
            bool          isBayInUse{ false };  // one of its doors is held open or still shutting
            bool          isDoorAjar{ false };
            bool          isPlayerWaiting{ false };
            double        dtMs{ 0.0 };
        };

        // On the way in the player sees the ramp come up. On the way out nobody does, so it is told to be up at once, and only
        // moves if that has not worked. Can also start while the ramp still comes down from the last time.
        void Start(bool isBoarding) noexcept
        {
            *this = {};
            m_isBoarding = isBoarding;
            m_phase = Phase::kRaising;
        }

        [[nodiscard]] Action Update(const Input& input) noexcept
        {
            using enum DoorOpenState;
            m_waitedMs += input.dtMs;

            switch (m_phase) {
            case Phase::kIdle:
                return Action::kNone;

            case Phase::kRaising:
                if (!input.isPlayerWaiting) {
                    Enter(Phase::kLowering);
                    return Action::kGiveUp;
                }
                if (input.ramp == kOpen && !m_hasMovedRamp) {
                    if (!m_isBoarding && m_waitedMs < kAtOnceMs) {
                        return Action::kNone;
                    }
                    m_hasMovedRamp = true;
                    m_waitedMs = 0.0;
                    return Action::kRaiseRamp;
                }
                if (input.ramp == kClosed || IsRampStuck(input.ramp == kOpen)) {
                    Enter(Phase::kDoorInUse);
                    m_isSealed = input.ramp == kClosed;
                    return Action::kOpenDoor;
                }
                return Action::kNone;

            case Phase::kDoorInUse:
                if (input.isBayInUse) {
                    m_waitedMs = 0.0;
                } else if (!input.isDoorAjar || m_waitedMs >= kDoorStuckMs) {
                    Enter(Phase::kLowering);
                }
                return Action::kNone;

            case Phase::kLowering:
                if (input.ramp == kOpen) {
                    // It may only just have been told to come up.
                    if (m_hasMovedRamp || m_waitedMs >= kRampStartsMs) {
                        Enter(Phase::kIdle);
                    }
                    return Action::kNone;
                }
                if (input.ramp == kClosed && !m_hasMovedRamp) {
                    m_hasMovedRamp = true;
                    m_waitedMs = 0.0;
                    return Action::kLowerRamp;
                }
                if (IsRampStuck(input.ramp == kClosed)) {
                    Enter(Phase::kIdle);
                    return Action::kDropRamp;
                }
                return Action::kNone;
            }
            return Action::kNone;
        }

        [[nodiscard]] Phase GetPhase() const noexcept { return m_phase; }
        [[nodiscard]] bool  IsBoarding() const noexcept { return m_isBoarding; }
        // The bay is shut off from the outside, and the door may open.
        [[nodiscard]] bool  IsSealed() const noexcept { return m_isSealed; }
        // The door has to stay as the cycle needs it, and the ship's interior has to stay loaded.
        [[nodiscard]] bool  IsBusy() const noexcept { return m_phase == Phase::kRaising || m_phase == Phase::kDoorInUse; }

    private:
        static constexpr double kAtOnceMs = 300.0;
        static constexpr double kRampStartsMs = 750.0;
        static constexpr double kRampStuckMs = 9000.0;  // the slowest one takes 6 s
        static constexpr double kDoorStuckMs = 5000.0;

        void Enter(Phase phase) noexcept
        {
            m_phase = phase;
            m_waitedMs = 0.0;
            m_hasMovedRamp = false;
            m_isSealed = false;
        }

        [[nodiscard]] bool IsRampStuck(bool hasNotStarted) const noexcept
        {
            return m_waitedMs >= (hasNotStarted ? kRampStartsMs : kRampStuckMs);
        }

        Phase  m_phase{ Phase::kIdle };
        bool   m_isBoarding{ false };
        bool   m_hasMovedRamp{ false };
        bool   m_isSealed{ false };
        double m_waitedMs{ 0.0 };
    };
}
