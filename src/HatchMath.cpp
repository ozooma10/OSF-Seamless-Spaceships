#include "HatchMath.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace OSF::Seamless
{
    namespace
    {
        constexpr float kApertureRadiusMeters = 0.75f;

        [[nodiscard]] bool IsFinite(const Vec3& v) noexcept
        {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        [[nodiscard]] float Dot(Vec2 a, Vec2 b) noexcept
        {
            return a.x * b.x + a.y * b.y;
        }

        // The game's own spot is up to 2 m away. Some ships have none, or one that belongs to another place.
        [[nodiscard]] bool IsUsableLanding(const Vec3& landing, const Vec3& hatch) noexcept
        {
            constexpr float kFarthestMeters = 4.0f;
            constexpr float kMostUpOrDownMeters = 0.75f;
            const float     meters = std::hypot(landing.x - hatch.x, landing.y - hatch.y);
            return IsBesideHatch(meters) && meters <= kFarthestMeters && std::fabs(landing.z - hatch.z) <= kMostUpOrDownMeters;
        }

        [[nodiscard]] HatchEnd BuildEnd(const HatchPlace& hatch, float landingLiftMeters) noexcept
        {
            constexpr float kBehindMeters = 1.20f;
            const Vec2      ahead = YawToForward2D(hatch.yaw);
            HatchEnd        end{ .pos = hatch.pos, .yaw = hatch.yaw, .right = { ahead.y, -ahead.x }, .ahead = ahead, .landing = hatch.landing };
            if (!IsUsableLanding(hatch.landing, hatch.pos)) {
                end.landing = PlaceFrom(hatch.pos, hatch.yaw, { 0.0f, -kBehindMeters, landingLiftMeters });
            }
            return end;
        }
    }

    std::optional<HatchShaft> BuildHatchShaft(const HatchPlace& outside, const HatchPlace& inside, float shipZ) noexcept
    {
        constexpr float kBayFloorLiftMeters = 0.10f;
        const auto      isShaftHeight = [](float meters) { return meters > 1.0f && meters < 12.0f; };
        const float     difference = inside.pos.z - outside.pos.z;
        const float     height = isShaftHeight(difference + shipZ) ? difference + shipZ : difference;
        if (!isShaftHeight(height) || !IsFinite(outside.pos) || !IsFinite(inside.pos) || !std::isfinite(outside.yaw) ||
            !std::isfinite(inside.yaw)) {
            return std::nullopt;
        }
        return HatchShaft{ .outside = BuildEnd(outside, kBayFloorLiftMeters), .inside = BuildEnd(inside, 0.0f), .height = height };
    }

    float MetersAboveFoot(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept
    {
        return pos.z - shaft.End(isInside).pos.z + (isInside ? shaft.height : 0.0f);
    }

    float MetersFromHatch(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept
    {
        const Vec3& hatch = shaft.End(isInside).pos;
        return std::hypot(pos.x - hatch.x, pos.y - hatch.y);
    }

    DoorwayFrame BuildHatchFrame(const HatchShaft& shaft, bool toInside) noexcept
    {
        const auto& start = shaft.End(!toInside);
        const auto& finish = shaft.End(toInside);
        return DoorwayFrame{
            .valid = true,
            .doorAPos = start.pos,
            .doorBPos = { finish.pos.x, finish.pos.y, finish.pos.z + (toInside ? -shaft.height : shaft.height) },
            .nAIn = { -start.ahead.x, -start.ahead.y },
            .nAOut = start.ahead,
            .rightA = start.right,
            .nBIn = finish.ahead,
            .rightB = finish.right,
            .deltaYawRad = WrapAnglePi(finish.yaw - start.yaw)
        };
    }

    Vec3 CarryAcrossShaft(const HatchShaft& shaft, Vec3 pos, bool toInside) noexcept
    {
        return TransformPointAcrossDoorway(BuildHatchFrame(shaft, toInside), pos).posB;
    }

    bool IsInHatchsWay(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept
    {
        constexpr float kPlayerMeters = 0.35f;
        return !(MetersFromHatch(shaft, pos, isInside) >= kApertureRadiusMeters + kPlayerMeters);
    }

    bool IsInShaft(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept
    {
        constexpr float kAroundMeters = 0.20f;
        constexpr float kOffBayFloorMeters = 0.35f;
        constexpr float kBelowShipFloorMeters = 0.15f;
        const float     up = MetersAboveFoot(shaft, pos, isInside);
        return MetersFromHatch(shaft, pos, isInside) < kApertureRadiusMeters + kAroundMeters &&
               (isInside ? up < shaft.height - kBelowShipFloorMeters : up > kOffBayFloorMeters);
    }

    bool ShouldShutHatch(const HatchShaft& shaft, Vec3 pos, bool isInside, float openSec, bool keepOpenWhileNearShip) noexcept
    {
        constexpr float kInsideMeters = 2.0f;  // farther than the game's own spot beside it, so turning straight back works
        constexpr float kLongestSec = 10.0f;
        if (IsInHatchsWay(shaft, pos, isInside)) {
            return false;
        }
        const Vec3& hatch = shaft.End(isInside).pos;
        const float meters = std::hypot(pos.x - hatch.x, pos.y - hatch.y, pos.z - hatch.z);
        const float outsideMeters = keepOpenWhileNearShip ? kBayKeepOpenRadiusMeters : kArrivalDoorCloseDistMeters;
        return meters >= (isInside ? kInsideMeters : outsideMeters) || (!keepOpenWhileNearShip && openSec >= kLongestSec);
    }

    bool IsUpInShaft(float metersAboveFoot, bool wasUp) noexcept
    {
        return metersAboveFoot >= (wasUp ? 0.35f : 0.50f);
    }

    bool IsPassingBayRoof(const HatchShaft& shaft, Vec3 pos, bool isInside, float speedUp, bool wasPassing) noexcept
    {
        constexpr float kFallingSpeed = -0.50f;
        constexpr float kFloorNeededMeters = 0.70f;
        const float     up = MetersAboveFoot(shaft, pos, isInside);
        if (speedUp < kFallingSpeed && up <= kFloorNeededMeters) {
            return false;
        }
        return MetersFromHatch(shaft, pos, isInside) <= kApertureRadiusMeters + (wasPassing ? 0.30f : 0.15f) &&
               IsUpInShaft(up, wasPassing) && up <= shaft.height + (wasPassing ? 0.60f : 0.45f);
    }

    std::optional<Vec3> FindFreeCrossing(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept
    {
        constexpr float kMarginMeters = 0.25f;
        constexpr float kPastMiddleMeters = 0.15f;
        constexpr float kBeyondMeters = 1.50f;
        const float     up = MetersAboveFoot(shaft, pos, isInside);
        const float     middle = shaft.height / 2.0f;
        if (!(MetersFromHatch(shaft, pos, isInside) <= kApertureRadiusMeters + kMarginMeters) || !(up >= -kBeyondMeters) ||
            up > shaft.height + kBeyondMeters) {
            return std::nullopt;
        }
        const bool isAcross = isInside ? up <= middle - kPastMiddleMeters : up >= middle + kPastMiddleMeters;
        return isAcross ? std::optional{ CarryAcrossShaft(shaft, pos, !isInside) } : std::nullopt;
    }

    bool IsClearOfLadder(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept
    {
        const auto& hatch = shaft.End(isInside);
        return IsClearOfLadder(hatch.pos, hatch.yaw, pos);
    }

    bool IsClearOfLadder(Vec3 hatchPos, float hatchYaw, Vec3 pos) noexcept
    {
        constexpr float kHalfWidthMeters = 0.50f;
        constexpr float kNearestMeters = 0.63f;  // from the middle of the hatch to the nearest and the farthest part
        constexpr float kFarthestMeters = 1.12f;
        constexpr float kPlayerMeters = 0.40f;  // the player's radius and a little more
        const Vec2      ahead = YawToForward2D(hatchYaw);
        const Vec2      offset{ pos.x - hatchPos.x, pos.y - hatchPos.y };
        const float     metersAside = Dot(offset, { ahead.y, -ahead.x });
        const float     metersAhead = Dot(offset, ahead);
        const float     awayX = std::max(std::fabs(metersAside) - kHalfWidthMeters, 0.0f);
        const float     awayY = std::max({ kNearestMeters - metersAhead, metersAhead - kFarthestMeters, 0.0f });
        return std::hypot(awayX, awayY) >= kPlayerMeters;
    }

    bool IsInFrontOfLadder(Vec3 hatchPos, float hatchYaw, Vec3 pos) noexcept
    {
        constexpr float kPlayerMeters = 0.35f;
        return Dot({ pos.x - hatchPos.x, pos.y - hatchPos.y }, YawToForward2D(hatchYaw)) <= kHatchToLadderMeters - kPlayerMeters;
    }

    bool IsLookingAtLadder(const HatchShaft& shaft, Vec3 pos, bool isInside, Vec3 viewPos, Vec3 viewDir) noexcept
    {
        constexpr float kReachMeters = 2.4f;  // the game's own for prompts
        constexpr float kMostBelowFloorMeters = 0.50f;
        constexpr float kMostAboveFloorMeters = 1.00f;
        constexpr float kCenterMeters = 0.18f;  // of the shaft, from the middle of the hatch towards the ladder
        // Seen from inside, the ladder stands a little above the floor and runs down through the opening.
        constexpr float kTopAboveFloorMeters = 1.45f;
        constexpr float kSeenBelowFloorMeters = 1.50f;

        const float length = std::hypot(viewDir.x, viewDir.y, viewDir.z);
        if (!IsFinite(pos) || !IsFinite(viewPos) || !std::isfinite(length) || length < 1.0e-3f) {
            return false;
        }

        // Off the floor the player is jumping, boosting or falling through the hatch.
        const auto& hatch = shaft.End(isInside);
        const Vec3  center = PlaceFrom(hatch.pos, hatch.yaw, { 0.0f, kCenterMeters, 0.0f });
        if (std::hypot(pos.x - center.x, pos.y - center.y) > kReachMeters || pos.z < hatch.pos.z - kMostBelowFloorMeters ||
            pos.z > hatch.pos.z + kMostAboveFloorMeters) {
            return false;
        }

        // The ladder and its opening are an upright cylinder. Find the stretch of the view that is inside its sides.
        const Vec3  dir{ viewDir.x / length, viewDir.y / length, viewDir.z / length };
        const float x = viewPos.x - center.x;
        const float y = viewPos.y - center.y;
        const float a = dir.x * dir.x + dir.y * dir.y;
        const float b = x * dir.x + y * dir.y;
        const float c = x * x + y * y - kApertureRadiusMeters * kApertureRadiusMeters;
        float       enter = 0.0f;
        float       leave = std::numeric_limits<float>::max();
        if (a > 1.0e-6f) {
            const float discriminant = b * b - a * c;
            if (discriminant < 0.0f) {
                return false;
            }
            const float root = std::sqrt(discriminant);
            enter = std::max((-b - root) / a, 0.0f);
            leave = (-b + root) / a;
        } else if (c > 0.0f) {
            return false;
        }
        if (leave < enter) {
            return false;
        }

        const float lowZ = hatch.pos.z - (isInside ? kSeenBelowFloorMeters : 0.0f);
        const float highZ = hatch.pos.z + (isInside ? kTopAboveFloorMeters : shaft.height);
        const float enterZ = viewPos.z + dir.z * enter;
        const float leaveZ = viewPos.z + dir.z * leave;
        return std::max(enterZ, leaveZ) >= lowZ && std::min(enterZ, leaveZ) <= highZ;
    }

    std::optional<Vec3> FindLadderPromptSpot(const HatchShaft& shaft, Vec3 promptPos) noexcept
    {
        constexpr float kLidPromptMeters = 2.95f;  // where the model has its LookAtNode
        constexpr float kSpotMeters = 1.50f;       // below the eyes, so looking down keeps it in front
        constexpr float kToleranceMeters = 0.25f;
        const auto&     hatch = shaft.outside;
        const float     away = std::hypot(promptPos.x - hatch.pos.x, promptPos.y - hatch.pos.y, promptPos.z - hatch.pos.z - kLidPromptMeters);
        return away < kToleranceMeters ? std::optional{ PlaceFrom(hatch.pos, hatch.yaw, { 0.0f, kHatchToLadderMeters, kSpotMeters }) } :
                                         std::nullopt;
    }

    BodyTransform TurnHalfAroundLadder(const BodyTransform& hatchBody) noexcept
    {
        BodyTransform turned = hatchBody;
        for (std::size_t i = 0; i < 3; ++i) {
            const float x = hatchBody[i];
            const float y = hatchBody[4 + i];
            turned[i] = -x;
            turned[4 + i] = -y;
            turned[12 + i] = hatchBody[12 + i] + 2.0f * kHatchToLadderMeters * y;
        }
        return turned;
    }

    Vec3 PlaceFrom(Vec3 origin, float yaw, Vec3 offset) noexcept
    {
        const Vec3 turned = RotateVelocityXY(offset, yaw);
        return { origin.x + turned.x, origin.y + turned.y, origin.z + turned.z };
    }
}
