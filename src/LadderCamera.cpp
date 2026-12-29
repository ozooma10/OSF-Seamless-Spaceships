#include "LadderCamera.h"

#include "HatchMath.h"

#include <algorithm>
#include <cmath>

namespace OSF::Seamless
{
    namespace
    {
        constexpr float  kNeckMeters = 1.525f;
        constexpr double kGlideMs = 550.0;  // the game takes 500 ms to bring the player to the ladder

        [[nodiscard]] float Ease(float x) noexcept
        {
            x = std::clamp(x, 0.0f, 1.0f);
            return x * x * (3.0f - 2.0f * x);
        }

        [[nodiscard]] Vec3 Add(const Vec3& a, float share, const Vec3& b) noexcept { return { a.x + share * b.x, a.y + share * b.y, a.z + share * b.z }; }

        // Around the player, and straight only if one of the places is on top of them.
        [[nodiscard]] Vec3 BlendAroundPlayer(const Vec3& from, const Vec3& to, float share) noexcept
        {
            constexpr float kBesideMeters = 0.3f;
            const float     fromMeters = std::hypot(from.x, from.y);
            const float     toMeters = std::hypot(to.x, to.y);
            const float     z = std::lerp(from.z, to.z, share);
            if (std::min(fromMeters, toMeters) < kBesideMeters) {
                return Vec3{ std::lerp(from.x, to.x, share), std::lerp(from.y, to.y, share), z };
            }
            const float fromAngle = std::atan2(from.x, from.y);
            const float angle = fromAngle + share * WrapAnglePi(std::atan2(to.x, to.y) - fromAngle);
            const float meters = std::lerp(fromMeters, toMeters, share);
            return Vec3{ meters * std::sin(angle), meters * std::cos(angle), z };
        }
    }

    CameraPlace ComputeCameraPlace(float climbedMeters, const LadderShape& ladder) noexcept
    {
        constexpr float kComesInFrom = -1.05f;     // from the underside to the neck
        constexpr float kIsInAt = -0.2f;
        constexpr float kBacksOffFrom = 0.1f;      // from the ship's floor to the neck
        constexpr float kIsBackAt = 0.9f;
        constexpr float kCloseMeters = 0.58f;      // what the game itself left in the opening, which reaches 0.78 m to its sides
        constexpr float kFarMeters = 0.95f;        // the Nova's racks start 1.1 m from the ladder
        constexpr float kAsideMeters = 0.29f;      // comes out as about 0.21 m in the game, which is what is wanted

        const float neck = climbedMeters + kNeckMeters;
        const float amount = Ease((neck - ladder.undersideMeters - kComesInFrom) / (kIsInAt - kComesInFrom));
        const float backedOff = Ease((neck - ladder.height - kBacksOffFrom) / (kIsBackAt - kBacksOffFrom));
        const float meters = std::lerp(kCloseMeters, kFarMeters, backedOff);
        return CameraPlace{ .amount = amount, .meters = meters, .angle = std::asin(kAsideMeters / meters) };
    }

    float ComputeCameraShare(Vec3 playerPos, Vec3 cameraPos, const CameraPlace& place) noexcept
    {
        constexpr float kClosestMeters = 0.429f;  // where the share is 0
        const float     distance = std::hypot(cameraPos.x - playerPos.x, cameraPos.y - playerPos.y, cameraPos.z - playerPos.z - kNeckMeters);
        if (distance <= place.meters) {
            return 1.0f;
        }
        return std::lerp(1.0f, std::max(place.meters - kClosestMeters, 0.0f) / (distance - kClosestMeters), place.amount);
    }

    float ComputeCameraTurn(Vec3 playerPos, float playerHeading, Vec3 cameraPos, const CameraPlace& place) noexcept
    {
        const float x = cameraPos.x - playerPos.x;
        const float y = cameraPos.y - playerPos.y;
        const float sin = std::sin(playerHeading);
        const float cos = std::cos(playerHeading);
        const float isAt = std::atan2(x * cos - y * sin, -x * sin - y * cos);
        return place.amount * std::clamp(place.angle - isAt, 0.0f, place.angle);
    }

    Vec3 TurnCamera(Vec3 playerPos, Vec3 cameraPos, float turn) noexcept
    {
        const float x = cameraPos.x - playerPos.x;
        const float y = cameraPos.y - playerPos.y;
        const float cos = std::cos(turn);
        const float sin = std::sin(turn);
        return Vec3{ playerPos.x + x * cos - y * sin, playerPos.y + y * cos + x * sin, cameraPos.z };
    }

    CameraPose ComputeCameraPose(Vec3 cameraPos, const CameraAxes& axes, Vec3 playerPos, float playerHeading) noexcept
    {
        const Vec3 offset{ cameraPos.x - playerPos.x, cameraPos.y - playerPos.y, cameraPos.z - playerPos.z };
        return CameraPose{ .pos = PlaceFrom(Vec3{}, -playerHeading, offset),
            .yaw = WrapAnglePi(std::atan2(axes.ahead.x, axes.ahead.y) - playerHeading),
            .pitch = std::asin(std::clamp(axes.ahead.z, -1.0f, 1.0f)) };
    }

    Vec3 ComputeCameraPos(const CameraPose& pose, Vec3 playerPos, float playerHeading) noexcept
    {
        return PlaceFrom(playerPos, playerHeading, pose.pos);
    }

    CameraAxes TurnCameraAxes(const CameraAxes& axes, float yaw, float pitch) noexcept
    {
        const float sin = std::sin(yaw);
        const float cos = std::cos(yaw);
        const auto  turn = [&](const Vec3& v) { return Vec3{ v.x * cos + v.y * sin, v.y * cos - v.x * sin, v.z }; };
        const auto  tilt = [&](const Vec3& v, const Vec3& towards) { return Add(Add({}, std::cos(pitch), v), std::sin(pitch), towards); };
        return CameraAxes{ .right = turn(axes.right),
            .ahead = turn(tilt(axes.ahead, axes.up)),
            .up = turn(tilt(axes.up, Add({}, -1.0f, axes.ahead))) };
    }

    void CameraGlide::Follow(const ViewFrame& last, const ViewFrame& now, const CameraPose& shown, double sinceLadderMs, double nowMs) noexcept
    {
        constexpr double kLongestMs = 1000.0;  // a change of cells takes a while
        if (now.view == PlayerView::kFirstPerson) {
            m_isStarted = false;
        } else if (last.view != PlayerView::kNone && now != last && sinceLadderMs < kLongestMs) {
            m_from = shown;
            m_startedMs = nowMs;
            m_isStarted = true;
        }
    }

    bool CameraGlide::IsUnderWay(double nowMs) const noexcept
    {
        return m_isStarted && nowMs - m_startedMs < kGlideMs;
    }

    CameraPose CameraGlide::ComputePose(const CameraPose& wanted, double nowMs) const noexcept
    {
        const float share = m_isStarted ? Ease(static_cast<float>((nowMs - m_startedMs) / kGlideMs)) : 1.0f;
        return CameraPose{ .pos = BlendAroundPlayer(m_from.pos, wanted.pos, share),
            .yaw = m_from.yaw + share * WrapAnglePi(wanted.yaw - m_from.yaw),
            .pitch = std::lerp(m_from.pitch, wanted.pitch, share) };
    }
}
