#include "DoorwayMath.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace OSF::Seamless
{
    namespace
    {
        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kTwoPi = 6.28318530717958647692f;
        constexpr float kMinSidePointDist = 0.15f;
        constexpr float kMaxSidePointDist = 15.0f;
        constexpr float kMinAxisAlignDot = 0.70f;
        constexpr float kMinConstrainedAxisAlignDot = 0.50f;
        constexpr float kMinExpectedYawDot = 0.50f;
        constexpr float kMaxDoorPitchRollRad = 0.05f;
        constexpr float kMaxDestZDelta = 1.25f;
        constexpr float kMaxPitchRad = 1.48f;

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

        [[nodiscard]] Vec3 OffsetAlongThinAxis(const DoorEndpoint& door, float offset) noexcept
        {
            if (door.archetype.thinAxis == DoorThinAxis::kAny) {
                return door.pos;
            }
            const float c = std::cos(door.rot.z);
            const float s = std::sin(door.rot.z);
            const Vec2  axis = (door.archetype.thinAxis == DoorThinAxis::kLocalX) ? Vec2{ c, -s } : Vec2{ s, c };
            return Vec3{ door.pos.x + axis.x * offset, door.pos.y + axis.y * offset, door.pos.z };
        }

        [[nodiscard]] bool ComputeSnappedDoorNormal(
            Vec3         doorPos,
            float        doorRotZ,
            Vec3         interiorSidePoint,
            Vec2&        outNormal,
            float&       outBestDot,
            DoorThinAxis thinAxis,
            bool         hasExpectedOutwardYaw,
            float        expectedOutwardYaw) noexcept
        {
            outNormal = Vec2{};
            outBestDot = 0.0f;

            if (!IsFiniteVec3(doorPos) || !IsFiniteVec3(interiorSidePoint) || !std::isfinite(doorRotZ)) {
                return false;
            }
            if (hasExpectedOutwardYaw && !std::isfinite(expectedOutwardYaw)) {
                hasExpectedOutwardYaw = false;
            }

            const float dx = interiorSidePoint.x - doorPos.x;
            const float dy = interiorSidePoint.y - doorPos.y;
            const float len = std::hypot(dx, dy);
            if (len > kMaxSidePointDist) {
                return false;
            }

            Vec2 dir{};
            if (len < kMinSidePointDist) {
                if (!hasExpectedOutwardYaw) {
                    return false;
                }
                dir = YawToForward2D(expectedOutwardYaw);
            } else {
                dir = Vec2{ dx / len, dy / len };
            }

            const Vec2 localY = YawToForward2D(doorRotZ);
            const Vec2 localX = RightOf(localY);

            Vec2        candidates[4]{};
            std::size_t candidateCount = 0;
            if (thinAxis == DoorThinAxis::kLocalX) {
                candidates[0] = localX;
                candidates[1] = Vec2{ -localX.x, -localX.y };
                candidateCount = 2;
            } else if (thinAxis == DoorThinAxis::kLocalY) {
                candidates[0] = localY;
                candidates[1] = Vec2{ -localY.x, -localY.y };
                candidateCount = 2;
            } else {
                candidates[0] = localX;
                candidates[1] = Vec2{ -localX.x, -localX.y };
                candidates[2] = localY;
                candidates[3] = Vec2{ -localY.x, -localY.y };
                candidateCount = 4;
            }

            float bestDot = -2.0f;
            Vec2  bestAxis{};
            for (std::size_t i = 0; i < candidateCount; ++i) {
                const float d = Dot2(dir, candidates[i]);
                if (d > bestDot) {
                    bestDot = d;
                    bestAxis = candidates[i];
                }
            }

            const float minDot = (thinAxis == DoorThinAxis::kAny) ? kMinAxisAlignDot : kMinConstrainedAxisAlignDot;
            if (bestDot < minDot) {
                return false;
            }

            if (hasExpectedOutwardYaw) {
                const Vec2  expectedDir = YawToForward2D(expectedOutwardYaw);
                const float expectedDot = Dot2(expectedDir, bestAxis);
                if (thinAxis == DoorThinAxis::kAny) {
                    if (expectedDot < kMinExpectedYawDot) {
                        return false;
                    }
                } else if (expectedDot < -kMinExpectedYawDot) {
                    return false;
                }
            }

            outNormal = bestAxis;
            outBestDot = bestDot;
            return true;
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

    float Forward2DToYaw(Vec2 forward) noexcept
    {
        return std::atan2(forward.x, forward.y);
    }

    DoorArchetypeInfo GetShipDoorArchetypeGeometry(std::uint32_t baseFormId) noexcept
    {
        switch (baseFormId) {
        // Horizontal ship landing bay doors & bulkheads (verified Starfield.esm float OBND):
        // - ExLg (Taiyo Ship Bed 200): width 2.40 m, thin axis LocalY, planeOffset=+0.570 m
        // - ExSm (Stroud Stability Pro): width 1.71 m, thin axis LocalX, planeOffset=+0.639 m
        // The two exterior ones are each used by a single bay design, which fixes their distance to the seam.
        case 0x001721E1u:  // ShpGenIntPerSmWallMid_ExLg_LandingBayDoor01_LoadExterior
            return DoorArchetypeInfo{ false, DoorThinAxis::kLocalY, 0.570f, 2.40f, 2.50f, -0.60f, 0.09f };
        case 0x001FCA00u:  // ShpGenIntPerSmWallMid_ExLg_LandingBayDoor01_Load
        case 0x000F009Du:  // ShipExtDoor_ShpGenIntPerSmWallMid_ExLg_Door01_Load
        case 0x0021A34Fu:  // ShpGenIntPerSmWallMid_ExLg_Door01_Load
            return DoorArchetypeInfo{ false, DoorThinAxis::kLocalY, 0.570f, 2.40f, 2.50f };

        case 0x0016C025u:  // ShpGenIntPerSmWallMid_ExSm_LandingBayDoor01_LoadExterior
            return DoorArchetypeInfo{ false, DoorThinAxis::kLocalX, 0.639f, 1.71f, 2.69f, -0.20f, 0.01f };
        case 0x001FCA01u:  // ShpGenIntPerSmWallMid_ExSm_LandingBayDoor01_Load
        case 0x000F009Eu:  // ShipExtDoor_ShpGenIntPerSmWallMid_ExSm_Door01_Load
        case 0x0021A34Eu:  // ShpGenIntPerSmWallMid_ExSm_Door01_Load
            return DoorArchetypeInfo{ false, DoorThinAxis::kLocalX, 0.639f, 1.71f, 2.69f };

        // Vertical floor/ceiling ladder hatches (thin axis LocalZ; blacklisted for horizontal doorway walk-through)
        case 0x00144F85u:  // ShipFloorLoadHatch
        case 0x00144F86u:  // ShipExtDoor_ShipCeilingLoadHatch
        case 0x00009CF4u:  // ShipDockingHatchCeiling01
        case 0x00205AA6u:  // ShipDockingHatchFloor
            return DoorArchetypeInfo{ true, DoorThinAxis::kLocalZ, 0.0f, 1.50f, 1.50f };

        // Blacklisted: lift/legacy hatches, static-plug dockers, Starborn special portals
        case 0x00051CE8u:  // ShipLDDoorFloor01
        case 0x0000B7D3u:  // ShipLDMidSock1
        case 0x00010064u:  // ShipRotoLiftDoor
        case 0x00169FABu:  // ShpGenIntPerSmWallMid_ExLg_DockingDoor01_Load
        case 0x0005E82Fu:  // ShpGenIntPerSmWallMid_ExSm_DockingDoor01_Load
        case 0x00001B9Eu:  // ShpGenIntPerSmWallMid_ExLg_DockingDoor01_Load_AlwaysRed
        case 0x0003E236u:  // UC01_ExLg_DockingDoor01_Load
        case 0x00010825u:  // StarbornShipExt_InvisibleDoor01_Load01
        case 0x003DA141u:  // StarbornShipInt_Door02_Load01
        case 0x003DA13Fu:  // StarbornShipInt_Door01_Load01
        case 0x0003EEA7u:  // StarbornTempleDoor_04
            return DoorArchetypeInfo{ true, DoorThinAxis::kAny, 0.0f, 0.0f, 0.0f };

        default:
            return DoorArchetypeInfo{};
        }
    }

    DoorwayFrame BuildDoorwayFrame(const DoorEndpoint& doorA, const DoorEndpoint& doorB) noexcept
    {
        DoorwayFrame frame{};
        if (doorA.archetype.blacklisted || doorB.archetype.blacklisted ||
            doorA.archetype.thinAxis == DoorThinAxis::kLocalZ ||
            doorB.archetype.thinAxis == DoorThinAxis::kLocalZ) {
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

        Vec2  nAIn{};
        float dotA = 0.0f;
        if (!ComputeSnappedDoorNormal(
                shiftedPosA, doorA.rot.z, doorA.interiorSidePoint,
                nAIn, dotA, doorA.archetype.thinAxis, doorA.hasExpectedOutwardYaw, doorA.expectedOutwardYaw)) {
            return frame;
        }

        Vec2  nBIn{};
        float dotB = 0.0f;
        if (!ComputeSnappedDoorNormal(
                shiftedPosB, doorB.rot.z, doorB.interiorSidePoint,
                nBIn, dotB, doorB.archetype.thinAxis, doorB.hasExpectedOutwardYaw, doorB.expectedOutwardYaw)) {
            return frame;
        }

        const Vec2  nAOut{ -nAIn.x, -nAIn.y };
        const float yawAOut = Forward2DToYaw(nAOut);
        const float yawBIn = Forward2DToYaw(nBIn);

        frame.valid = true;
        frame.doorAPos = shiftedPosA;
        frame.doorARotZ = doorA.rot.z;
        frame.doorBPos = shiftedPosB;
        frame.doorBRotZ = doorB.rot.z;
        frame.nAIn = nAIn;
        frame.nAOut = nAOut;
        frame.rightA = RightOf(nAOut);
        frame.nBIn = nBIn;
        frame.rightB = RightOf(nBIn);
        frame.deltaYawRad = WrapAnglePi(yawBIn - yawAOut);
        frame.axisAlignDotA = dotA;
        frame.axisAlignDotB = dotB;
        return frame;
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
        out.doorARotZ = frame.doorBRotZ;
        out.doorBPos = frame.doorAPos;
        out.doorBRotZ = frame.doorARotZ;
        out.nAIn = newNAIn;
        out.nAOut = newNAOut;
        out.rightA = RightOf(newNAOut);
        out.nBIn = newNBIn;
        out.rightB = RightOf(newNBIn);
        out.deltaYawRad = WrapAnglePi(Forward2DToYaw(newNBIn) - Forward2DToYaw(newNAOut));
        out.axisAlignDotA = frame.axisAlignDotB;
        out.axisAlignDotB = frame.axisAlignDotA;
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
        std::uint8_t             doorBOpenState,
        bool                     destinationReady,
        double                   elapsedMs,
        bool                     armed,
        const WalkThroughConfig& cfg) noexcept
    {
        HorizontalArrivalReturnResult res{};
        res.armed = armed;
        if (!flippedFrame.valid || !IsFiniteVec3(playerPos) || !std::isfinite(elapsedMs) || elapsedMs < 0.0) {
            return res;
        }
        res.sample = SamplePlayerAtDoorA(flippedFrame, playerPos);

        // OpenState: 1=Open, 2=Opening; closed/closing doors cannot be walked back through.
        if (doorBOpenState != 1u && doorBOpenState != 2u) {
            return res;
        }

        res.armed = armed ||
                    res.sample.signedDist >= kHorizontalReturnWalkRearmDistMeters ||
                    (elapsedMs >= kHorizontalReturnWalkSettleMs &&
                     res.sample.signedDist >= kHorizontalReturnWalkSettleMinDistMeters);

        if (!destinationReady || elapsedMs < kHorizontalReturnWalkMinMs) {
            return res;
        }

        const float commitAt = res.armed ? cfg.triggerDistMeters : -kHorizontalReturnWalkUnarmedDepthMeters;
        if (res.sample.signedDist <= commitAt &&
            res.sample.signedDist >= -cfg.maxPastPlaneMeters &&
            std::fabs(res.sample.lateralOffset) <= cfg.maxLateralTriggerMeters &&
            std::fabs(res.sample.deltaZ) <= cfg.maxDeltaZMeters) {
            res.commit = true;
        }
        return res;
    }

    WalkThroughStepResult EvaluateWalkThroughStep(
        const DoorwayFrame&      frame,
        Vec3                     playerPos,
        std::uint8_t             openState,
        bool                     destinationReady,
        double                   elapsedMs,
        const WalkThroughConfig& cfg) noexcept
    {
        WalkThroughStepResult res{};
        res.sample = SamplePlayerAtDoorA(frame, playerPos);

        // OpenState: 0=None, 1=Open, 2=Opening, 3=Closed, 4=Closing.
        if (openState == 0u || openState == 3u || openState == 4u) {
            res.action = WalkThroughAction::kCancelKeepDoorState;
            res.reason = WalkThroughCancelReason::kDoorClosedByExternal;
            return res;
        }
        if (!destinationReady) {
            res.action = WalkThroughAction::kCancelAndCloseDoor;
            res.reason = WalkThroughCancelReason::kDestinationNotReady;
            return res;
        }
        if (res.sample.dist3D > cfg.cancelDistMeters) {
            res.action = WalkThroughAction::kCancelAndCloseDoor;
            res.reason = WalkThroughCancelReason::kPlayerWalkedAway;
            return res;
        }
        if (elapsedMs >= cfg.timeoutMs && res.sample.dist3D >= ShutDoorClearanceMeters(frame.atSeam)) {
            res.action = WalkThroughAction::kCancelAndCloseDoor;
            res.reason = WalkThroughCancelReason::kTimedOut;
            return res;
        }
        if (res.sample.signedDist <= cfg.triggerDistMeters &&
            res.sample.signedDist >= -cfg.maxPastPlaneMeters &&
            std::fabs(res.sample.lateralOffset) <= cfg.maxLateralTriggerMeters &&
            std::fabs(res.sample.deltaZ) <= cfg.maxDeltaZMeters) {
            res.action = WalkThroughAction::kCommit;
            res.reason = WalkThroughCancelReason::kNone;
            return res;
        }

        res.action = WalkThroughAction::kWait;
        return res;
    }

    ContinuousArrival ComputeContinuousArrival(
        const DoorwayFrame& frame,
        Vec3                playerPos,
        Vec3                playerRot) noexcept
    {
        ContinuousArrival out{};
        const auto        across = TransformPointAcrossDoorway(frame, playerPos);
        out.position = across.valid ? across.posB : frame.doorBPos;
        if (frame.atSeam) {
            out.position = AtLeastPastDoorB(frame, out.position, kMinArrivalPastSeam);
        }
        out.position.z = (std::max)(out.position.z, frame.doorBPos.z);  // below the floor, the game pushes them back out
        out.rotation.x = std::isfinite(playerRot.x) ? std::clamp(playerRot.x, -kMaxPitchRad, kMaxPitchRad) : 0.0f;
        out.rotation.y = 0.0f;
        out.rotation.z = std::isfinite(playerRot.z) ? WrapAngle2Pi(playerRot.z + frame.deltaYawRad) : 0.0f;
        return out;
    }

    Vec3 MoveClearOfShutDoor(const DoorwayFrame& frame, Vec3 arrival) noexcept
    {
        return AtLeastPastDoorB(frame, arrival, ShutDoorClearanceMeters(frame.atSeam));
    }

    std::optional<Vec3> StepOutOfDoorway(
        const DoorwayFrame&      frame,
        Vec3                     playerPos,
        const WalkThroughConfig& cfg) noexcept
    {
        if (!frame.valid || !IsFiniteVec3(playerPos)) {
            return std::nullopt;
        }
        const auto sample = SamplePlayerAtDoorA(frame, playerPos);
        if (sample.signedDist >= ShutDoorClearanceMeters(frame.atSeam) || sample.signedDist < -cfg.maxPastPlaneMeters ||
            std::fabs(sample.lateralOffset) > cfg.maxLateralTriggerMeters || std::fabs(sample.deltaZ) > cfg.maxDeltaZMeters) {
            return std::nullopt;
        }
        return MoveClearOfShutDoor(FlipDoorwayFrame(frame), playerPos);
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
        float                    effectiveCloseDistMeters,
        bool                     atSeam,
        const WalkThroughConfig& cfg,
        bool                     keepOpenWhileNearShip,
        float                    keepOpenRadiusMeters) noexcept
    {
        if (!std::isfinite(elapsedMs) || !IsFiniteVec3(doorBPos) || !IsFiniteVec3(playerPos)) {
            return false;
        }
        if (elapsedMs < cfg.arrivalDoorMinOpenMs) {
            return false;
        }

        const float dx = playerPos.x - doorBPos.x;
        const float dy = playerPos.y - doorBPos.y;
        const float dz = playerPos.z - doorBPos.z;
        const float dist2D = std::hypot(dx, dy);
        const float dist3D = std::sqrt(dx * dx + dy * dy + dz * dz);

        if (keepOpenWhileNearShip) {
            const float radius = (std::isfinite(keepOpenRadiusMeters) && keepOpenRadiusMeters > 0.0f)
                                     ? keepOpenRadiusMeters
                                     : cfg.arrivalDoorCloseDistMeters;
            return dist3D >= (std::max)({ cfg.arrivalDoorCloseDistMeters, effectiveCloseDistMeters, radius });
        }

        const float closeDist = (std::max)(cfg.arrivalDoorCloseDistMeters, effectiveCloseDistMeters);
        return dist3D >= closeDist ||
               (elapsedMs >= cfg.arrivalDoorCloseTimeoutMs && dist2D >= ShutDoorClearanceMeters(atSeam));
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
        return { .position = player, .yaw = Forward2DToYaw({ m_crossing.x - player.x, m_crossing.y - player.y }) };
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
