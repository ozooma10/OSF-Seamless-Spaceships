#include "DoorwayMath.h"

#include "HatchMath.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace OSF::Seamless
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kTwoPi = 6.28318530717958647692f;
        constexpr float kMinSidePointDist = 0.15f;
        constexpr float kMaxSidePointDist = 15.0f;
        constexpr float kMinAxisAlignDot = 0.50f;
        constexpr float kMinExpectedYawDot = 0.50f;
        constexpr float kMaxDoorPitchRollRad = 0.05f;
        constexpr float kMaxDestZDelta = 1.25f;

        // Where the player counts as going through a doorway.
        constexpr float kCrossingDistMeters = 0.02f;
        constexpr float kMaxPastPlaneMeters = 1.50f;
        constexpr float kMaxLateralMeters = 1.20f;
        constexpr float kMaxDeltaZMeters = 1.50f;

        constexpr double kArrivalDoorMinOpenMs = 1200.0;

        // The cabin door sits at the seam on some walls and up to 1.25 m inside it on Nova's.
        constexpr float kMinCabinDoorPastSeam = -0.10f;
        constexpr float kMaxCabinDoorPastSeam = 1.35f;
        constexpr float kMaxSeamSideError = 0.15f;
        constexpr float kMaxSeamHeadingErrorRad = 0.02f;
        // The cabin has no floor before the seam. Measured live: all 6 walks that arrived 1 to 18 mm short of it flung the
        // player into the ship at 4 to 6 m/s, and none of the 10 that arrived past it did.
        constexpr float kMinArrivalPastSeam = 0.02f;
        // Measured live: the player starts to sink 0.3 m before the seam.
        constexpr float kBayFloorSinkMeters = 0.40f;
        constexpr float kBayFloorPastSeamMeters = 0.10f;
        constexpr float kBayFloorHalfWidthMeters = 1.20f;
        constexpr float kBayFloorSlipMeters = 0.03f;
        constexpr float kBayFloorMaxSlipMeters = 0.60f;

        // Whether a player who is this close to the plane is in the opening, and not beside, above or far behind it.
        [[nodiscard]] bool IsInOpening(const DoorwaySample& sample, float maxSignedDist) noexcept
        {
            return sample.signedDist <= maxSignedDist &&
                   sample.signedDist >= -kMaxPastPlaneMeters &&
                   std::fabs(sample.lateralOffset) <= kMaxLateralMeters &&
                   std::fabs(sample.deltaZ) <= kMaxDeltaZMeters;
        }

        [[nodiscard]] bool IsFiniteVec3(Vec3 v) noexcept
        {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        }

        [[nodiscard]] float Dot2(Vec2 a, Vec2 b) noexcept
        {
            return a.x * b.x + a.y * b.y;
        }

        [[nodiscard]] Vec2 RightOf(Vec2 forward) noexcept
        {
            return Vec2{ forward.y, -forward.x };
        }

        // Moves a spot in Cell B further in, until it is this far past the crossing plane.
        [[nodiscard]] Vec3 AtLeastPastDoorB(const DoorwayFrame& frame, Vec3 pos, float meters) noexcept
        {
            const float depth = Dot2(Vec2{ pos.x - frame.doorBPos.x, pos.y - frame.doorBPos.y }, frame.nBIn);
            const float push = (std::max)(0.0f, meters - depth);
            return Vec3{ pos.x + frame.nBIn.x * push, pos.y + frame.nBIn.y * push, pos.z };
        }

        [[nodiscard]] Vec2 ThinAxisOf(const DoorEndpoint& door) noexcept
        {
            return DoorThinAxis2D(door.archetype.thinAxis, door.rot.z);
        }

        [[nodiscard]] Vec3 OffsetAlongThinAxis(const DoorEndpoint& door, float offset) noexcept
        {
            const Vec2 axis = ThinAxisOf(door);
            return Vec3{ door.pos.x + axis.x * offset, door.pos.y + axis.y * offset, door.pos.z };
        }

        // The direction along the door's thin axis that leads to its own side, or nothing when that does not fit the door.
        [[nodiscard]] std::optional<Vec2> SnappedDoorNormal(const DoorEndpoint& door, Vec3 doorPos) noexcept
        {
            const bool  hasExpectedYaw = door.hasExpectedOutwardYaw && std::isfinite(door.expectedOutwardYaw);
            const float dx = door.interiorSidePoint.x - doorPos.x;
            const float dy = door.interiorSidePoint.y - doorPos.y;
            const float len = std::hypot(dx, dy);
            if (len > kMaxSidePointDist) {
                return std::nullopt;
            }

            Vec2 dir{};
            if (len < kMinSidePointDist) {
                if (!hasExpectedYaw) {
                    return std::nullopt;
                }
                dir = YawToForward2D(door.expectedOutwardYaw);
            } else {
                dir = Vec2{ dx / len, dy / len };
            }

            const Vec2  axis = ThinAxisOf(door);
            const float dot = Dot2(dir, axis);
            if (std::fabs(dot) < kMinAxisAlignDot) {
                return std::nullopt;
            }
            const Vec2 normal = dot > 0.0f ? axis : Vec2{ -axis.x, -axis.y };
            if (hasExpectedYaw && Dot2(YawToForward2D(door.expectedOutwardYaw), normal) < -kMinExpectedYawDot) {
                return std::nullopt;
            }
            return normal;
        }
    }

    float WrapAnglePi(float radians) noexcept
    {
        if (!std::isfinite(radians)) {
            return 0.0f;
        }
        float r = std::fmod(radians + kPi, kTwoPi);
        if (r < 0.0f) {
            r += kTwoPi;
        }
        r -= kPi;
        if (r <= -kPi + 1e-6f) {
            r = kPi;
        }
        return r;
    }

    float WrapAngle2Pi(float radians) noexcept
    {
        if (!std::isfinite(radians)) {
            return 0.0f;
        }
        float r = std::fmod(radians, kTwoPi);
        if (r < 0.0f) {
            r += kTwoPi;
        }
        if (r >= kTwoPi) {
            r = 0.0f;
        }
        return r;
    }

    Vec2 YawToForward2D(float yawRad) noexcept
    {
        return Vec2{ std::sin(yawRad), std::cos(yawRad) };
    }

    Vec2 DoorThinAxis2D(DoorThinAxis axis, float yawRad) noexcept
    {
        const Vec2 localY = YawToForward2D(yawRad);
        return axis == DoorThinAxis::kLocalX ? RightOf(localY) : localY;
    }

    float Forward2DToYaw(Vec2 forward) noexcept
    {
        return std::atan2(forward.x, forward.y);
    }

    DoorwayFrame BuildDoorwayFrame(const DoorEndpoint& doorA, const DoorEndpoint& doorB) noexcept
    {
        DoorwayFrame frame{};
        if (doorA.archetype.thinAxis == DoorThinAxis::kNone || doorB.archetype.thinAxis == DoorThinAxis::kNone) {
            return frame;
        }
        if (!IsFiniteVec3(doorA.pos) || !IsFiniteVec3(doorA.rot) || !IsFiniteVec3(doorA.interiorSidePoint) ||
            !IsFiniteVec3(doorB.pos) || !IsFiniteVec3(doorB.rot) || !IsFiniteVec3(doorB.interiorSidePoint)) {
            return frame;
        }
        if (std::fabs(doorA.rot.x) > kMaxDoorPitchRollRad || std::fabs(doorA.rot.y) > kMaxDoorPitchRollRad ||
            std::fabs(doorB.rot.x) > kMaxDoorPitchRollRad || std::fabs(doorB.rot.y) > kMaxDoorPitchRollRad) {
            return frame;
        }
        if (std::fabs(doorB.interiorSidePoint.z - doorB.pos.z) > kMaxDestZDelta) {
            return frame;
        }

        const Vec3 shiftedPosA = OffsetAlongThinAxis(doorA, doorA.archetype.planeOffsetLocal);
        const Vec3 shiftedPosB = OffsetAlongThinAxis(doorB, doorB.archetype.planeOffsetLocal);

        const auto nAIn = SnappedDoorNormal(doorA, shiftedPosA);
        const auto nBIn = SnappedDoorNormal(doorB, shiftedPosB);
        if (!nAIn || !nBIn) {
            return frame;
        }

        const Vec2  nAOut{ -nAIn->x, -nAIn->y };
        const float yawAOut = Forward2DToYaw(nAOut);
        const float yawBIn = Forward2DToYaw(*nBIn);

        frame.valid = true;
        frame.doorAPos = shiftedPosA;
        frame.doorBPos = shiftedPosB;
        frame.nAIn = *nAIn;
        frame.nAOut = nAOut;
        frame.rightA = RightOf(nAOut);
        frame.nBIn = *nBIn;
        frame.rightB = RightOf(*nBIn);
        frame.deltaYawRad = WrapAnglePi(yawBIn - yawAOut);
        return frame;
    }

    std::optional<float> ComputeBayHullSeamOffset(
        const DoorEndpoint& bayDoor,
        Vec2                bayToCabin,
        Vec3                hullPos,
        float               halfExtentMeters,
        float               minDoorDeltaZ,
        float               maxDoorDeltaZ) noexcept
    {
        constexpr float kMaxHullSideMeters = 0.75f;
        constexpr float kMinBaySeamDistMeters = 0.05f;
        constexpr float kMaxBaySeamDistMeters = 1.50f;

        if (bayDoor.archetype.thinAxis == DoorThinAxis::kNone ||
            !IsFiniteVec3(bayDoor.pos) || !IsFiniteVec3(bayDoor.rot) || !IsFiniteVec3(hullPos) ||
            !std::isfinite(bayToCabin.x) || !std::isfinite(bayToCabin.y) ||
            !std::isfinite(halfExtentMeters) || halfExtentMeters <= 0.0f ||
            !std::isfinite(minDoorDeltaZ) || !std::isfinite(maxDoorDeltaZ)) {
            return std::nullopt;
        }

        const float nLen = std::hypot(bayToCabin.x, bayToCabin.y);
        if (!(nLen > 0.5f) || !std::isfinite(nLen)) {
            return std::nullopt;
        }
        const Vec2 n{ bayToCabin.x / nLen, bayToCabin.y / nLen };
        const Vec2 right = RightOf(n);

        const float dz = bayDoor.pos.z - hullPos.z;
        if (dz < minDoorDeltaZ || dz > maxDoorDeltaZ) {
            return std::nullopt;
        }

        const float dx = bayDoor.pos.x - hullPos.x;
        const float dy = bayDoor.pos.y - hullPos.y;
        const float along = dx * n.x + dy * n.y;
        const float side = dx * right.x + dy * right.y;
        const float seamDist = halfExtentMeters - along;
        if (std::fabs(side) > kMaxHullSideMeters ||
            seamDist < kMinBaySeamDistMeters || seamDist > kMaxBaySeamDistMeters) {
            return std::nullopt;
        }

        const float axisDot = Dot2(ThinAxisOf(bayDoor), n);
        if (std::fabs(axisDot) < kMinAxisAlignDot) {
            return std::nullopt;
        }
        return axisDot > 0.0f ? seamDist : -seamDist;
    }

    bool MoveFrameToSeam(
        DoorwayFrame&       frame,
        const DoorEndpoint& bayDoor,
        Vec3                cabinDoorPos,
        Vec3                shipPos,
        float               shipRotZ,
        bool                boarding) noexcept
    {
        if (!frame.valid || bayDoor.archetype.seamOffsetLocal == 0.0f ||
            !IsFiniteVec3(cabinDoorPos) || !IsFiniteVec3(shipPos) || !std::isfinite(shipRotZ)) {
            return false;
        }

        const Vec3  seamOutside = OffsetAlongThinAxis(bayDoor, bayDoor.archetype.seamOffsetLocal);
        const float dx = seamOutside.x - shipPos.x;
        const float dy = seamOutside.y - shipPos.y;
        const float c = std::cos(shipRotZ);
        const float s = std::sin(shipRotZ);
        const Vec3  seamInside{ dx * c - dy * s, dx * s + dy * c, cabinDoorPos.z };

        const Vec2  intoCabin = boarding ? frame.nBIn : frame.nAIn;
        const Vec2  toCabinDoor{ cabinDoorPos.x - seamInside.x, cabinDoorPos.y - seamInside.y };
        const float pastSeam = Dot2(toCabinDoor, intoCabin);
        const float sideError = Dot2(toCabinDoor, RightOf(intoCabin));
        const float headingError = WrapAnglePi(frame.deltaYawRad + (boarding ? shipRotZ : -shipRotZ));
        if (pastSeam < kMinCabinDoorPastSeam || pastSeam > kMaxCabinDoorPastSeam ||
            std::fabs(sideError) > kMaxSeamSideError || std::fabs(headingError) > kMaxSeamHeadingErrorRad) {
            return false;
        }

        frame.doorAPos = boarding ? seamOutside : seamInside;
        frame.doorBPos = boarding ? seamInside : seamOutside;
        frame.doorAPos.z += bayDoor.archetype.seamFloorLocal;
        frame.doorBPos.z += bayDoor.archetype.seamFloorLocal;
        frame.atSeam = true;
        return true;
    }

    bool HasSlippedUnderBayFloor(const DoorwayFrame& frame, Vec3 playerPos) noexcept
    {
        const auto sample = SamplePlayerAtDoorA(frame, playerPos);
        return frame.atSeam &&
               sample.signedDist >= -kBayFloorPastSeamMeters && sample.signedDist <= kBayFloorSinkMeters &&
               std::fabs(sample.lateralOffset) <= kBayFloorHalfWidthMeters &&
               sample.deltaZ < -kBayFloorSlipMeters && sample.deltaZ > -kBayFloorMaxSlipMeters;
    }

    DoorwayFrame FlipDoorwayFrame(const DoorwayFrame& frame) noexcept
    {
        DoorwayFrame out{};
        if (!frame.valid) {
            return out;
        }
        const Vec2 newNAIn = frame.nBIn;
        const Vec2 newNAOut{ -frame.nBIn.x, -frame.nBIn.y };
        const Vec2 newNBIn = frame.nAIn;
        out.valid = true;
        out.doorAPos = frame.doorBPos;
        out.doorBPos = frame.doorAPos;
        out.nAIn = newNAIn;
        out.nAOut = newNAOut;
        out.rightA = RightOf(newNAOut);
        out.nBIn = newNBIn;
        out.rightB = RightOf(newNBIn);
        out.deltaYawRad = WrapAnglePi(Forward2DToYaw(newNBIn) - Forward2DToYaw(newNAOut));
        out.atSeam = frame.atSeam;
        return out;
    }

    DoorwaySample SamplePlayerAtDoorA(const DoorwayFrame& frame, Vec3 playerPos) noexcept
    {
        DoorwaySample s{};
        const float   rx = playerPos.x - frame.doorAPos.x;
        const float   ry = playerPos.y - frame.doorAPos.y;
        const float   rz = playerPos.z - frame.doorAPos.z;
        s.signedDist = rx * frame.nAIn.x + ry * frame.nAIn.y;
        s.lateralOffset = rx * frame.rightA.x + ry * frame.rightA.y;
        s.deltaZ = rz;
        s.dist3D = std::sqrt(rx * rx + ry * ry + rz * rz);
        return s;
    }

    HorizontalArrivalReturnResult EvaluateArrivalDoorReturnWalk(
        const DoorwayFrame&      flippedFrame,
        Vec3                     playerPos,
        DoorOpenState            doorBOpenState,
        bool                     destinationReady,
        double                   elapsedMs,
        bool                     armed) noexcept
    {
        HorizontalArrivalReturnResult res{};
        res.armed = armed;
        if (!flippedFrame.valid || !IsFiniteVec3(playerPos) || !std::isfinite(elapsedMs) || elapsedMs < 0.0) {
            return res;
        }
        res.sample = SamplePlayerAtDoorA(flippedFrame, playerPos);

        if (doorBOpenState != DoorOpenState::kOpen && doorBOpenState != DoorOpenState::kOpening) {
            return res;
        }

        res.armed = armed ||
                    res.sample.signedDist >= kHorizontalReturnWalkRearmDistMeters ||
                    (elapsedMs >= kHorizontalReturnWalkSettleMs &&
                     res.sample.signedDist >= kHorizontalReturnWalkSettleMinDistMeters);

        if (!destinationReady || elapsedMs < kHorizontalReturnWalkMinMs) {
            return res;
        }

        res.commit = IsInOpening(res.sample, res.armed ? kCrossingDistMeters : -kHorizontalReturnWalkUnarmedDepthMeters);
        return res;
    }

    WalkThroughStepResult EvaluateWalkThroughStep(
        const DoorwayFrame&      frame,
        Vec3                     playerPos,
        DoorOpenState            openState,
        bool                     destinationReady,
        BaySide                  side) noexcept
    {
        WalkThroughStepResult res{};
        res.sample = SamplePlayerAtDoorA(frame, playerPos);

        if (openState != DoorOpenState::kOpen && openState != DoorOpenState::kOpening) {
            res.action = WalkThroughAction::kCancelKeepDoorState;
            res.reason = WalkThroughCancelReason::kDoorClosedByExternal;
            return res;
        }
        if (!destinationReady) {
            res.action = WalkThroughAction::kCancelAndCloseDoor;
            res.reason = WalkThroughCancelReason::kDestinationNotReady;
            return res;
        }
        if (res.sample.dist3D >= BayCloseDistance(side)) {
            res.action = WalkThroughAction::kCancelAndCloseDoor;
            res.reason = WalkThroughCancelReason::kPlayerWalkedAway;
            return res;
        }
        if (IsInOpening(res.sample, kCrossingDistMeters)) {
            res.action = WalkThroughAction::kCommit;
            res.reason = WalkThroughCancelReason::kNone;
            return res;
        }

        if (side == BaySide::kExterior && openState == DoorOpenState::kOpening && frame.atSeam &&
            IsInOpening(res.sample, ShutDoorClearanceMeters(frame.atSeam))) {
            res.action = WalkThroughAction::kClearSwing;
        }
        return res;
    }

    ContinuousArrival ComputeContinuousArrival(
        const DoorwayFrame& frame,
        Vec3                playerPos,
        float               playerHeading) noexcept
    {
        ContinuousArrival out{};
        const auto        across = TransformPointAcrossDoorway(frame, playerPos);
        out.position = across.valid ? across.posB : frame.doorBPos;
        if (frame.atSeam) {
            out.position = AtLeastPastDoorB(frame, out.position, kMinArrivalPastSeam);
        }
        out.position.z = (std::max)(out.position.z, frame.doorBPos.z);  // below the floor, the game pushes them back out
        out.heading = std::isfinite(playerHeading) ? WrapAngle2Pi(playerHeading + frame.deltaYawRad) : 0.0f;
        return out;
    }

    Vec3 MoveClearOfShutDoor(const DoorwayFrame& frame, Vec3 arrival) noexcept
    {
        return AtLeastPastDoorB(frame, arrival, ShutDoorClearanceMeters(frame.atSeam));
    }

    bool IsInBayDoorway(const DoorwayFrame& frame, Vec3 playerPos) noexcept
    {
        return frame.valid && IsFiniteVec3(playerPos) &&
               IsInOpening(SamplePlayerAtDoorA(frame, playerPos), ShutDoorClearanceMeters(frame.atSeam));
    }

    std::optional<Vec3> StepOutOfDoorway(
        const DoorwayFrame& frame,
        Vec3                playerPos) noexcept
    {
        if (!IsInBayDoorway(frame, playerPos)) {
            return std::nullopt;
        }
        return MoveClearOfShutDoor(FlipDoorwayFrame(frame), playerPos);
    }

    bool IsClearOfDoorLeaf(
        const DoorwayFrame& flippedFrame,
        Vec3                doorPos,
        Vec3                playerPos,
        Vec3                cameraPos) noexcept
    {
        constexpr float kLeafMeters = 1.30f;
        const auto      isClear = [&](const Vec3& pos) {
            return std::hypot(pos.x - doorPos.x, pos.y - doorPos.y) > kLeafMeters && SamplePlayerAtDoorA(flippedFrame, pos).signedDist > 0.0f;
        };
        return isClear(playerPos) && isClear(cameraPos);
    }

    bool IsBehindOuterWall(const DoorwayFrame& outsideFrame, Vec3 cameraPos) noexcept
    {
        constexpr float kClearOfWallMeters = 1.50f;  // the wall of the Stroud bays stands up to 1 m out
        return outsideFrame.valid && SamplePlayerAtDoorA(outsideFrame, cameraPos).signedDist < kClearOfWallMeters;
    }

    float ShutDoorClearanceMeters(bool atSeam) noexcept
    {
        // A plane without a known seam already lies clear of the leaf. The seam lies behind it, by up to 1.25 m.
        return atSeam ? 1.60f : 0.45f;
    }

    bool ShouldAutoCloseArrivalDoor(
        Vec3                     doorBPos,
        Vec3                     playerPos,
        double                   elapsedMs,
        BaySide                  side) noexcept
    {
        if (!std::isfinite(elapsedMs) || !IsFiniteVec3(doorBPos) || !IsFiniteVec3(playerPos)) {
            return false;
        }
        if (elapsedMs < kArrivalDoorMinOpenMs) {
            return false;
        }

        const float dx = playerPos.x - doorBPos.x;
        const float dy = playerPos.y - doorBPos.y;
        const float dz = playerPos.z - doorBPos.z;
        return std::hypot(dx, dy, dz) >= BayCloseDistance(side);
    }

    DoorwayCameraTransform TransformPointAcrossDoorway(const DoorwayFrame& frame, Vec3 pointA) noexcept
    {
        DoorwayCameraTransform out{};
        if (!frame.valid || !IsFiniteVec3(pointA)) {
            return out;
        }
        const float rx = pointA.x - frame.doorAPos.x;
        const float ry = pointA.y - frame.doorAPos.y;
        const float rz = pointA.z - frame.doorAPos.z;
        const float depth = rx * frame.nAOut.x + ry * frame.nAOut.y;
        const float lat = rx * frame.rightA.x + ry * frame.rightA.y;

        out.posB.x = frame.doorBPos.x + frame.nBIn.x * depth + frame.rightB.x * lat;
        out.posB.y = frame.doorBPos.y + frame.nBIn.y * depth + frame.rightB.y * lat;
        out.posB.z = frame.doorBPos.z + rz;
        out.valid = IsFiniteVec3(out.posB);
        return out;
    }

    bool CompanionEntrance::HasRoomFor(Vec3 player) const noexcept
    {
        constexpr float kRoomForBothMeters = 1.3f;
        return m_spot && std::hypot(player.x - m_spot->x, player.y - m_spot->y) >= kRoomForBothMeters;
    }

    // Which way leads off the way through. Whoever has climbed down stands right at the ladder, on the side of its rungs, so
    // where they are says nothing about that.
    Vec2 CompanionEntrance::FindWayOff(Vec3 player) const noexcept
    {
        const Vec2 toPlayer{ player.x - m_crossing.x, player.y - m_crossing.y };
        if (m_besideHatch && !IsBesideHatch(std::hypot(toPlayer.x, toPlayer.y))) {
            return { m_besideHatch->x - m_crossing.x, m_besideHatch->y - m_crossing.y };
        }
        return toPlayer;
    }

    bool CompanionEntrance::Advance(double elapsedMs, Vec3 player, Vec3 camera, Vec3 viewDir) noexcept
    {
        constexpr float  kClearMeters = 2.5f;
        constexpr float  kBehindCameraMeters = 1.0f;
        constexpr float  kCompanionHeightMeters = 2.0f;
        constexpr double kLongestWaitMs = 10000.0;

        m_waitedMs += elapsedMs;
        if (!m_spot && std::hypot(player.x - m_crossing.x, player.y - m_crossing.y) >= kClearMeters) {
            m_spot = player;
        }
        const auto isBehindCamera = [&](float height) {
            const float ahead = (m_spot->x - camera.x) * viewDir.x + (m_spot->y - camera.y) * viewDir.y +
                                (m_spot->z + height - camera.z) * viewDir.z;
            return ahead <= -kBehindCameraMeters;
        };
        return m_waitedMs >= kLongestWaitMs ||
               (HasRoomFor(player) && isBehindCamera(0.0f) && isBehindCamera(kCompanionHeightMeters));
    }

    CompanionEntrance::Placement CompanionEntrance::Place(Vec3 player) const noexcept
    {
        if (HasRoomFor(player)) {
            const Vec2 toPlayer{ player.x - m_spot->x, player.y - m_spot->y };
            return { .position = *m_spot, .yaw = Forward2DToYaw(toPlayer), .metersFromPlayer = std::hypot(toPlayer.x, toPlayer.y) };
        }
        const Vec2 wayOff = FindWayOff(player);
        return { .position = player, .yaw = Forward2DToYaw({ -wayOff.x, -wayOff.y }) };
    }

    Vec3 RotateVelocityXY(Vec3 vel, float deltaYawRad) noexcept
    {
        if (!IsFiniteVec3(vel) || !std::isfinite(deltaYawRad)) {
            return Vec3{};
        }
        const float c = std::cos(deltaYawRad);
        const float s = std::sin(deltaYawRad);
        return Vec3{
            vel.x * c + vel.y * s,
            -vel.x * s + vel.y * c,
            vel.z
        };
    }

    const char* ResolveRedirectedShipDoorGraphPath(const char* path) noexcept
    {
        if (!path || path[0] == '\0') {
            return nullptr;
        }

        constexpr char        kSimplePrefix[] = "animtextdata\\tables\\graphs\\simpleopenclose";
        constexpr char        kSuffix[] = "_load.agx";
        constexpr std::size_t kPrefixLen = sizeof(kSimplePrefix) - 1u;
        constexpr std::size_t kSuffixLen = sizeof(kSuffix) - 1u;

        auto norm = [](char c) noexcept -> char {
            if (c == '/') {
                return '\\';
            }
            if (c >= 'A' && c <= 'Z') {
                return static_cast<char>(c - 'A' + 'a');
            }
            return c;
        };

        std::size_t len = 0u;
        while (path[len] != '\0') {
            if (len >= 260u) {
                return nullptr;
            }
            ++len;
        }
        if (len < kPrefixLen + kSuffixLen) {
            return nullptr;
        }
        for (std::size_t i = 0; i < kPrefixLen; ++i) {
            if (norm(path[i]) != kSimplePrefix[i]) {
                return nullptr;
            }
        }
        for (std::size_t i = 0; i < kSuffixLen; ++i) {
            if (norm(path[len - kSuffixLen + i]) != kSuffix[i]) {
                return nullptr;
            }
        }
        return "AnimTextData\\Tables\\Graphs\\SimpleOpenClose01.agx";
    }
}
