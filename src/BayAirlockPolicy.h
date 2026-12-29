#pragma once

#include "DoorwayMath.h"
#include "ShipPolicy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>

// A landing bay as an airlock, as far as that needs no game. The ramp is the outer door and the bay door or ladder hatch is
// the inner one, and only one of them is open at a time. BayAirlock does the rest.
namespace OSF::Seamless
{
    // The ramp of a bay and where it is, as seen from the bay's outside door. A ladder hatch is seen from its foot. Mods
    // build bays of their own around the same doors, so a ramp in any other place is not the one that shuts this bay.
    struct BayRampSpec
    {
        std::uint32_t outsideDoorBaseFormId;
        std::uint32_t rampBaseFormId;
        float         metersToRamp;   // to where the ramp has its origin
        float         metersToHinge;  // the floor of the bay up to there does not move
        float         metersToEnd;    // along the ground, with the ramp down
        float         halfWidthMeters;
    };

    inline constexpr auto kBayRamps = std::to_array<BayRampSpec>({
        // Taiyo Ship Bed 200, fore and aft
        {
            0x001721E1u,  // ShpGenIntPerSmWallMid_ExLg_LandingBayDoor01_LoadExterior
            0x0013FA3Au,  // SMOD_Bay_Taiyo_ShipBed-200_Ramp
            3.61f, 4.34f, 10.15f, 1.50f },
        // Stroud Stability Pro, port and starboard
        {
            0x0016C025u,  // ShpGenIntPerSmWallMid_ExSm_LandingBayDoor01_LoadExterior
            0x0013FA49u,  // SMOD_Bay_Stroud_StabilityPro_Ramp
            4.00f, 4.64f, 9.92f, 1.81f },
        // Nova NG-6. Finished ships have the ramp up to 8 cm further away than the bay itself
        {
            kFormIdOutsideHatch,
            0x00064DFFu,  // SMOD_Bay_Nova_NG-6_Ramp
            3.95f, 3.35f, 10.70f, 1.54f },
        // Deimos 120LD, fore and aft
        {
            kFormIdOutsideHatch,
            0x001437C5u,  // SMOD_Bay_Deimos_120LD_Ramp
            4.21f, 3.81f, 12.30f, 1.76f },
        // Hope 4
        {
            kFormIdOutsideHatch,
            0x00064ECEu,  // SMOD_Bay_Hope_Ramp_Activator
            4.39f, 6.64f, 11.65f, 3.30f },
    });

    [[nodiscard]] constexpr bool HasBayRamp(std::uint32_t outsideDoorBaseFormId) noexcept
    {
        return std::ranges::contains(kBayRamps, outsideDoorBaseFormId, &BayRampSpec::outsideDoorBaseFormId);
    }

    [[nodiscard]] constexpr bool IsBayRamp(std::uint32_t baseFormId) noexcept
    {
        return std::ranges::contains(kBayRamps, baseFormId, &BayRampSpec::rampBaseFormId);
    }

    // Null when that is not the ramp of the bay with this outside door.
    [[nodiscard]] inline const BayRampSpec* FindBayRampSpec(
        std::uint32_t outsideDoorBaseFormId, const Vec3& doorPos, std::uint32_t rampBaseFormId, const Vec3& rampPos) noexcept
    {
        constexpr float kToleranceMeters = 0.25f;
        const float     meters = std::hypot(rampPos.x - doorPos.x, rampPos.y - doorPos.y, rampPos.z - doorPos.z);
        const auto      found = std::ranges::find_if(kBayRamps, [&](const BayRampSpec& spec) {
            return spec.outsideDoorBaseFormId == outsideDoorBaseFormId && spec.rampBaseFormId == rampBaseFormId &&
                   std::fabs(meters - spec.metersToRamp) <= kToleranceMeters;
        });
        return found != kBayRamps.end() ? &*found : nullptr;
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
        constexpr float kAtHingeMeters = 0.3f;
        constexpr float kAtFootMeters = 0.7f;  // on its way up the ramp reaches a little further out
        constexpr float kBesideMeters = 0.5f;
        constexpr float kHeightMeters = 5.0f;

        const auto [side, out] = BayFloor{ doorPos, rampPos }.Find(pos);
        return std::fabs(pos.z - doorPos.z) <= kHeightMeters && out > spec.metersToHinge - kAtHingeMeters &&
               out < spec.metersToEnd + kAtFootMeters && std::fabs(side) < spec.halfWidthMeters + kBesideMeters;
    }

    // Whether a ramp on its way up takes someone along. People on the ground can walk below it by then.
    [[nodiscard]] inline bool IsCarriedByBayRamp(
        const BayRampSpec& spec, const Vec3& doorPos, const Vec3& rampPos, const Vec3& pos) noexcept
    {
        constexpr float kAboveGroundMeters = 1.2f;  // the ground is at least 1.5 m below the floor of the bay
        return pos.z > doorPos.z - kAboveGroundMeters && IsOnBayRamp(spec, doorPos, rampPos, pos);
    }

    // Whether the ramp has to wait for someone. On its way up it would take them along, and on its way down it would land on them.
    [[nodiscard]] inline bool IsInWayOfBayRamp(const BayRampSpec& spec, const Vec3& doorPos, const Vec3& rampPos, const Vec3& pos,
        bool isRaising, bool isRampDown) noexcept
    {
        const bool isCarried = IsCarriedByBayRamp(spec, doorPos, rampPos, pos);
        return IsOnBayRamp(spec, doorPos, rampPos, pos) && (isRaising ? isRampDown || isCarried : !isCarried);
    }

    // Whether someone stands on the floor that the ramp shuts in. The ground around the ship is further down.
    [[nodiscard]] inline bool IsInBay(const BayRampSpec& spec, const Vec3& doorPos, const Vec3& rampPos, const Vec3& pos) noexcept
    {
        constexpr float kBehindMeters = 4.0f;  // a ladder stands in the middle of its bay
        constexpr float kBesideMeters = 1.5f;
        constexpr float kHeightMeters = 1.0f;

        const auto [side, out] = BayFloor{ doorPos, rampPos }.Find(pos);
        return std::fabs(pos.z - doorPos.z) <= kHeightMeters && out > -kBehindMeters && out < spec.metersToHinge &&
               std::fabs(side) < spec.halfWidthMeters + kBesideMeters;
    }

    // Straight in from there to where the floor does not move, unless the player or somebody else is there already.
    [[nodiscard]] inline Vec3 FindSpotInBay(const BayRampSpec& spec, const Vec3& doorPos, const Vec3& rampPos, const Vec3& pos,
        const Vec3& playerPos, std::span<const Vec3> others) noexcept
    {
        constexpr std::array kRowsFromHingeMeters{ 0.6f, 1.6f };
        constexpr float      kFromMiddleMeters = 0.9f;  // the sides of the bay are not flat
        constexpr float      kFromPlayerMeters = 1.2f;
        constexpr float      kFromOthersMeters = 0.8f;

        const BayFloor floor{ doorPos, rampPos };
        const float    straightIn = std::clamp(floor.Find(pos).x, -kFromMiddleMeters, kFromMiddleMeters);
        std::array     sides{ straightIn, 0.0f, -kFromMiddleMeters, kFromMiddleMeters };
        std::ranges::sort(sides, {}, [&](float side) { return std::fabs(side - straightIn); });

        const auto isFarFrom = [](const Vec3& a, const Vec3& b, float meters) { return std::hypot(a.x - b.x, a.y - b.y) >= meters; };
        for (const float fromHinge : kRowsFromHingeMeters) {
            for (const float side : sides) {
                const Vec3 spot = floor.At({ side, spec.metersToHinge - fromHinge });
                if (isFarFrom(spot, playerPos, kFromPlayerMeters) &&
                    std::ranges::all_of(others, [&](const Vec3& other) { return isFarFrom(spot, other, kFromOthersMeters); })) {
                    return spot;
                }
            }
        }
        return floor.At({ straightIn, spec.metersToHinge - kRowsFromHingeMeters.front() });
    }

    // After a crossing in an airlock or in performance mode, the door shuts as soon as the player is clear of it. In third
    // person the camera can stay in the doorway for as long as they look away from it, and then it does not count any more.
    [[nodiscard]] constexpr bool ShouldShutBehindPlayer(bool isPlayerClear, bool isCameraClear, double elapsedMs) noexcept
    {
        constexpr double kShortestMs = 1200.0;
        constexpr double kCameraMs = 4000.0;
        return isPlayerClear && elapsedMs >= (isCameraClear ? kShortestMs : kCameraMs);
    }

    // An open ladder hatch in an airlock or in performance mode. It shuts as soon as the player is through. Before that they can
    // turn back in an airlock with the prompt's own button, or by stepping back. There is no room to walk away as far as they
    // would otherwise have to.
    class AirlockHatchWatch
    {
    public:
        void OnCrossed() noexcept { m_msSinceCrossing = 0.0; }

        // Clear means that neither the lid nor the ladder can touch them.
        [[nodiscard]] bool ShouldShut(bool isPlayerClear, float metersAway, double dtMs) noexcept
        {
            constexpr float  kPastPromptMeters = 2.6f;  // the prompt reaches 2.4 m
            constexpr double kSteppedBackMs = 3000.0;
            if (m_msSinceCrossing) {
                *m_msSinceCrossing += dtMs;
                return ShouldShutBehindPlayer(isPlayerClear, true, *m_msSinceCrossing);
            }
            m_msSteppedBack = isPlayerClear && metersAway >= kPastPromptMeters ? m_msSteppedBack + dtMs : 0.0;
            return m_msSteppedBack >= kSteppedBackMs;
        }

    private:
        std::optional<double> m_msSinceCrossing{};  // empty until the player has gone through
        double                m_msSteppedBack{ 0.0 };
    };

    // From the press on the bay door until the ramp is down again. The ramp may never lock anyone in or out: when it does not
    // move, or somebody is on it, the door opens without it. In the end it always comes down. The door also waits for the ship
    // to load, which the ramp usually hides.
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
            kDropRamp  // without the animation, when that did not work or somebody is on it
        };

        struct Input
        {
            DoorOpenState ramp{ DoorOpenState::kNone };
            bool          isBayInUse{ false };  // one of its doors is held open or still shutting
            bool          isDoorAjar{ false };
            bool          isDoorShutting{ false };
            bool          isPlayerInBay{ false };
            bool          isPlayerWaiting{ false };
            bool          isRampTaken{ false };  // by someone who is not for this mod to move
            bool          isShipLoaded{ true };  // or the player is in it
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
                m_isRampTaken = m_isRampTaken || (m_isBoarding && input.isRampTaken && input.ramp != kClosed);
                if (m_isRampTaken) {
                    if (m_hasMovedRamp && !m_hasDroppedRamp) {
                        m_hasDroppedRamp = true;
                        m_waitedMs = 0.0;
                        return Action::kDropRamp;
                    }
                    if (input.ramp != kOpen && m_waitedMs < (m_hasDroppedRamp ? kRampStartsMs : kRampStuckMs)) {
                        return Action::kNone;
                    }
                    return OpenOnceLoaded(input);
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
                    return OpenOnceLoaded(input);
                }
                return Action::kNone;

            case Phase::kDoorInUse:
                m_hasPlayerBoarded = m_hasPlayerBoarded || !input.isPlayerInBay;
                m_isPlayerLeaving = m_isPlayerLeaving || (input.isPlayerInBay && (input.isDoorShutting || m_hasPlayerBoarded));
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
                    if (input.isRampTaken && m_waitedMs < kWalkFromBelowMs) {
                        return Action::kNone;
                    }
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
        [[nodiscard]] bool  IsRampTaken() const noexcept { return m_isRampTaken; }  // so it did not come up this time
        // The bay is shut off from the outside, and the door may open.
        [[nodiscard]] bool  IsSealed() const noexcept { return m_isSealed; }
        // Whether everyone in the bay counts as inside an airlock. Their suits have to be on before the ramp comes down, and that
        // takes them seconds. So they do not on the way out, nor from when the door shuts on a player who stays in the bay, or
        // who comes back out of the ship. It ends for good then, as a suit that changes its mind can be seen and heard. When the
        // door shuts behind the player, companions may still be waiting to follow, and the ramp stays up for them.
        [[nodiscard]] bool  IsBaySafe() const noexcept { return m_isSealed && m_isBoarding && !m_isPlayerLeaving; }
        // The door has to stay as the cycle needs it, and the ship's interior has to stay loaded.
        [[nodiscard]] bool  IsBusy() const noexcept { return m_phase == Phase::kRaising || m_phase == Phase::kDoorInUse; }

    private:
        static constexpr double kAtOnceMs = 300.0;
        static constexpr double kRampStartsMs = 750.0;
        static constexpr double kRampStuckMs = 9000.0;  // the slowest one takes 7.4 s
        static constexpr double kDoorStuckMs = 5000.0;
        static constexpr double kWalkFromBelowMs = 3000.0;

        void Enter(Phase phase) noexcept
        {
            m_phase = phase;
            m_waitedMs = 0.0;
            m_hasMovedRamp = false;
            m_isSealed = false;
        }

        [[nodiscard]] Action OpenOnceLoaded(const Input& input) noexcept
        {
            if (!m_shipWait.IsOver(input.isShipLoaded, input.dtMs)) {
                return Action::kNone;
            }
            Enter(Phase::kDoorInUse);
            m_isSealed = !m_isRampTaken && input.ramp == DoorOpenState::kClosed;
            return Action::kOpenDoor;
        }

        [[nodiscard]] bool IsRampStuck(bool hasNotStarted) const noexcept
        {
            return m_waitedMs >= (hasNotStarted ? kRampStartsMs : kRampStuckMs);
        }

        Phase  m_phase{ Phase::kIdle };
        bool   m_isBoarding{ false };
        bool   m_hasMovedRamp{ false };
        bool   m_isSealed{ false };
        bool   m_isRampTaken{ false };
        bool   m_hasDroppedRamp{ false };
        bool   m_hasPlayerBoarded{ false };
        bool   m_isPlayerLeaving{ false };
        double m_waitedMs{ 0.0 };

        ShipLoadWait m_shipWait{};
    };

    // Bells warn whoever is in the bay that the ramp moves. They begin to ring when this turns true. Before the ramp comes down
    // that is as the door shuts, and not again once it starts to move.
    [[nodiscard]] constexpr bool IsAirlockWarning(AirlockCycle::Phase phase, bool isDoorShutting, bool isPlayerInBay) noexcept
    {
        using enum AirlockCycle::Phase;
        return isPlayerInBay && (phase == kRaising || (phase == kDoorInUse && isDoorShutting));
    }
}
