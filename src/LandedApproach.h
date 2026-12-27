#pragma once

#include "ShipPolicy.h"

namespace OSF::Seamless
{
    // One sample per approach check. A door press takes its own path and never waits for this prediction.
    class LandedApproach
    {
    public:
        struct Entrance
        {
            std::uint32_t shipId;
            std::uint32_t doorId;
            std::uint32_t baseId;
            Vec3          position;
            float         yaw;
        };

        [[nodiscard]] bool WantsInterior(
            const Entrance& entrance, Vec3 player, double nowMs, bool loaded, bool busy) noexcept
        {
            constexpr double kReturnMs = 2500.0;
            constexpr double kMaxSampleGapMs = 350.0;
            const double dt = nowMs - m_sampleMs;
            const bool same = m_doorId == entrance.doorId && m_shipId == entrance.shipId && m_doorId != 0;
            if (!same) {
                m_lastApproachMs = nowMs;
            }
            const bool continuous = same && dt > 0.0 && dt <= kMaxSampleGapMs;
            const bool movingIn = !busy && continuous && HeadsForDoor(entrance, m_player, player, dt);
            // Standing on the hatch or directly in the threshold is already a boarding position.
            const auto& door = entrance.position;
            const bool atDoor = !busy && std::hypot(player.x - door.x, player.y - door.y, player.z - door.z) <= 1.0f &&
                                (!continuous || std::hypot(player.x - m_player.x, player.y - m_player.y) < kMinStepMeters);
            const bool approaching = atDoor || (movingIn && m_wasMovingIn);
            m_shipId = entrance.shipId;
            m_doorId = entrance.doorId;
            m_player = player;
            m_sampleMs = nowMs;
            m_wasMovingIn = movingIn;
            if (approaching) {
                m_lastApproachMs = nowMs;
            }
            // Give the first step back a chance to be confirmed before unloading. One step cannot renew the timer.
            return approaching || (loaded && (movingIn || nowMs - m_lastApproachMs < kReturnMs));
        }

    private:
        static constexpr float kMinStepMeters = 0.04f;

        [[nodiscard]] static bool HeadsForDoor(const Entrance& entrance, Vec3 previous, Vec3 player, double dtMs) noexcept
        {
            const auto& door = entrance.position;
            const float dx = player.x - previous.x;
            const float dy = player.y - previous.y;
            const float step = std::hypot(dx, dy);
            const float x = door.x - player.x;
            const float y = door.y - player.y;
            const float z = door.z - player.z;
            // Allow a climb up the ramp. Reject jitter, teleports and movement on the roof.
            constexpr float kMaxSpeedMetersPerSecond = 18.0f;
            if (!(step >= kMinStepMeters && std::hypot(step, player.z - previous.z) <= kMaxSpeedMetersPerSecond * dtMs / 1000.0 &&
                    z >= -1.5f && z <= 4.0f &&
                    std::hypot(x, y, z) <= kLandedPreMountRadiusMeters)) {
                return false;
            }

            // Project the path in the pad plane. It must be closing and pass within two metres of the entrance.
            if (dx * x + dy * y < 0.75f * step * std::hypot(x, y) || std::abs(dx * y - dy * x) > 2.0f * step) {
                return false;
            }

            // Only the known exterior bulkheads have a reliable front. Ladders can be approached from any side.
            const auto doorway = GetShipDoorArchetypeGeometry(entrance.baseId);
            if (doorway.seamOffsetLocal == 0.0f) {
                return true;
            }
            const auto out = DoorThinAxis2D(doorway.thinAxis, entrance.yaw);
            return x * out.x + y * out.y < 0.0f && dx * out.x + dy * out.y < -0.35f * step;
        }

        std::uint32_t m_shipId{};
        std::uint32_t m_doorId{};
        Vec3          m_player{};
        double        m_sampleMs{};
        double        m_lastApproachMs{};
        bool          m_wasMovingIn{};
    };
}
