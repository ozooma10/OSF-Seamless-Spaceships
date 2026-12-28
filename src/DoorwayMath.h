#pragma once

#include <cstdint>
#include <optional>

namespace OSF::Seamless
{
    struct Vec2
    {
        float x{ 0.0f };
        float y{ 0.0f };
    };

    struct Vec3
    {
        float x{ 0.0f };
        float y{ 0.0f };
        float z{ 0.0f };
    };

    // What the engine's GetOpenState returns for a door.
    enum class DoorOpenState : std::uint8_t
    {
        kNone = 0,
        kOpen,
        kOpening,
        kClosed,
        kClosing
    };

    [[nodiscard]] constexpr bool IsDoorMoving(DoorOpenState state) noexcept
    {
        return state == DoorOpenState::kOpening || state == DoorOpenState::kClosing;
    }

    // The way through a door leads along this axis of its own.
    enum class DoorThinAxis : std::uint8_t
    {
        kNone = 0,  // not a doorway to walk through
        kLocalX,
        kLocalY
    };

    struct DoorArchetypeInfo
    {
        DoorThinAxis thinAxis{ DoorThinAxis::kNone };
        float        planeOffsetLocal{ 0.0f };
        // Landing bay doors only: from the door to the seam, where the bay's floor ends and the cabin's begins.
        float        seamOffsetLocal{ 0.0f };
        float        seamFloorLocal{ 0.0f };  // height of that floor above the door, on both sides
    };

    struct DoorEndpoint
    {
        Vec3              pos{};
        Vec3              rot{};
        Vec3              interiorSidePoint{};
        DoorArchetypeInfo archetype{};
        bool              hasExpectedOutwardYaw{ false };
        float             expectedOutwardYaw{ 0.0f };
    };

    struct DoorwayFrame
    {
        bool  valid{ false };
        Vec3  doorAPos{};
        Vec3  doorBPos{};
        Vec2  nAIn{};   // unit 2D normal pointing into Cell A (player side)
        Vec2  nAOut{};  // unit 2D normal pointing through Door A
        Vec2  rightA{};
        Vec2  nBIn{};   // unit 2D normal pointing into Cell B (destination side)
        Vec2  rightB{};
        float deltaYawRad{ 0.0f };
        bool  atSeam{ false };  // both planes are the same spot on the ship, so crossing does not move the player
    };

    struct DoorwaySample
    {
        float signedDist{ 0.0f };     // > 0 on player's side of Door A, <= 0 past doorway plane
        float lateralOffset{ 0.0f };  // along rightA
        float deltaZ{ 0.0f };
        float dist3D{ 0.0f };
    };

    // Outside, close once the player has cleared the entrance. Inside, keep the existing walk-back range.
    enum class BaySide { kExterior, kInterior };
    [[nodiscard]] constexpr float BayCloseDistance(BaySide side) noexcept
    {
        return side == BaySide::kExterior ? 6.0f : 30.0f;
    }

    enum class WalkThroughAction : std::uint8_t
    {
        kWait = 0,
        kClearSwing,  // in reach of the opening leaf, still short of the seam
        kCommit,
        kCancelAndCloseDoor,
        kCancelKeepDoorState
    };

    enum class WalkThroughCancelReason : std::uint8_t
    {
        kNone = 0,
        kPlayerWalkedAway,
        kDoorClosedByExternal,
        kDestinationNotReady
    };

    struct WalkThroughStepResult
    {
        WalkThroughAction       action{ WalkThroughAction::kWait };
        WalkThroughCancelReason reason{ WalkThroughCancelReason::kNone };
        DoorwaySample           sample{};
    };

    struct ContinuousArrival
    {
        Vec3  position{};
        float heading{ 0.0f };
    };

    struct DoorwayCameraTransform
    {
        bool valid{ false };
        Vec3 posB{};
    };

    inline constexpr float  kHorizontalReturnWalkRearmDistMeters = 0.45f;
    inline constexpr float  kHorizontalReturnWalkSettleMinDistMeters = 0.12f;
    inline constexpr double kHorizontalReturnWalkSettleMs = 600.0;
    // Turning straight back before the walk back is armed still crosses, but only this far past the plane, so that
    // settling after an arrival cannot bounce the player to the other side.
    inline constexpr float  kHorizontalReturnWalkUnarmedDepthMeters = 0.10f;
    // Nobody can turn around faster than this. Going back before it means the arrival itself moved the player, and leaving
    // that soon freezes the game for seconds, because the world they just left has to load again.
    inline constexpr double kHorizontalReturnWalkMinMs = 300.0;

    struct HorizontalArrivalReturnResult
    {
        bool          armed{ false };
        bool          commit{ false };
        DoorwaySample sample{};
    };

    [[nodiscard]] float         WrapAnglePi(float radians) noexcept;
    [[nodiscard]] float         WrapAngle2Pi(float radians) noexcept;
    [[nodiscard]] Vec2          YawToForward2D(float yawRad) noexcept;
    [[nodiscard]] Vec2          DoorThinAxis2D(DoorThinAxis axis, float yawRad) noexcept;
    [[nodiscard]] float         Forward2DToYaw(Vec2 forward) noexcept;
    [[nodiscard]] DoorwayFrame  BuildDoorwayFrame(const DoorEndpoint& doorA, const DoorEndpoint& doorB) noexcept;
    // Checks whether a landing bay hull at hullPos (whose snap seam lies halfExtentMeters from its origin along
    // bayToCabin) owns bayDoor, and returns bayDoor's signed seamOffsetLocal along its thin axis.
    [[nodiscard]] std::optional<float> ComputeBayHullSeamOffset(
        const DoorEndpoint& bayDoor,
        Vec2                bayToCabin,
        Vec3                hullPos,
        float               halfExtentMeters,
        float               minDoorDeltaZ,
        float               maxDoorDeltaZ) noexcept;
    // Moves both planes to the seam between bay and cabin. A landed ship's cabins use the ship's own coordinates, so its
    // position and heading say where that spot is inside. Leaves the frame alone and returns false when the seam is
    // unknown for this door, or when the two doors do not meet there.
    [[nodiscard]] bool          MoveFrameToSeam(
        DoorwayFrame&       frame,
        const DoorEndpoint& bayDoor,
        Vec3                cabinDoorPos,
        Vec3                shipPos,
        float               shipRotZ,
        bool                boarding) noexcept;
    // A bay's floor ends at the seam, and the game already lets the player sink over the last bit of it. Door A has to be
    // the bay door.
    [[nodiscard]] bool          HasSlippedUnderBayFloor(const DoorwayFrame& frame, Vec3 playerPos) noexcept;
    [[nodiscard]] DoorwayFrame  FlipDoorwayFrame(const DoorwayFrame& frame) noexcept;
    [[nodiscard]] DoorwaySample SamplePlayerAtDoorA(const DoorwayFrame& frame, Vec3 playerPos) noexcept;

    [[nodiscard]] HorizontalArrivalReturnResult EvaluateArrivalDoorReturnWalk(
        const DoorwayFrame&      flippedFrame,
        Vec3                     playerPos,
        DoorOpenState            doorBOpenState,
        bool                     destinationReady,
        double                   elapsedMs,
        bool                     armed) noexcept;

    [[nodiscard]] WalkThroughStepResult EvaluateWalkThroughStep(
        const DoorwayFrame&      frame,
        Vec3                     playerPos,
        DoorOpenState            openState,
        bool                     destinationReady,
        BaySide                  side) noexcept;

    [[nodiscard]] ContinuousArrival ComputeContinuousArrival(
        const DoorwayFrame& frame,
        Vec3                playerPos,
        float               playerHeading) noexcept;

    // Where to stand after crossing when Door B is shut: far enough past its leaf not to be caught in it.
    [[nodiscard]] Vec3 MoveClearOfShutDoor(const DoorwayFrame& frame, Vec3 arrival) noexcept;

    // Door A is on the player's side, including after a crossing when the frame has been flipped.
    [[nodiscard]] bool IsInBayDoorway(const DoorwayFrame& frame, Vec3 playerPos) noexcept;

    // Where a player in Cell A has to stand before Door A shuts at once, or nothing when it would not catch them.
    [[nodiscard]] std::optional<Vec3> StepOutOfDoorway(
        const DoorwayFrame& frame,
        Vec3                playerPos) noexcept;

    // Whether the door that the player came through can be solid again. The camera follows a few meters behind them, and with
    // something solid in between the game would pull it forward at once. Door A has to be that door.
    [[nodiscard]] bool IsClearOfDoorLeaf(
        const DoorwayFrame& flippedFrame,
        Vec3                doorPos,
        Vec3                playerPos,
        Vec3                cameraPos) noexcept;

    // Whether the camera could see the back of a wall that stands just outside the doorway of a bay. From farther out only its
    // front is seen. Door A has to be the one outside.
    [[nodiscard]] bool IsBehindOuterWall(const DoorwayFrame& outsideFrame, Vec3 cameraPos) noexcept;

    // How far from a crossing plane a player has to be before the door next to it may shut without catching them.
    [[nodiscard]] float ShutDoorClearanceMeters(bool atSeam) noexcept;

    [[nodiscard]] bool ShouldAutoCloseArrivalDoor(
        Vec3                     doorBPos,
        Vec3                     playerPos,
        double                   elapsedMs,
        BaySide                  side) noexcept;

    [[nodiscard]] DoorwayCameraTransform TransformPointAcrossDoorway(
        const DoorwayFrame& frame,
        Vec3                pointA) noexcept;

    // Companions stay behind for a moment when the player walks through. They come in where the player first stood
    // clear of the way through, which is a spot with a floor and room to stand, once the camera has left it behind.
    class CompanionEntrance
    {
    public:
        struct Placement
        {
            Vec3  position{};
            float yaw{ 0.0f };
            float metersFromPlayer{ 0.0f };
        };

        CompanionEntrance() = default;
        explicit CompanionEntrance(Vec3 crossing) noexcept
            : m_crossing(crossing)
        {
        }
        // A ladder hatch, and the spot beside it where the game puts whoever comes through.
        CompanionEntrance(Vec3 hatch, Vec3 besideHatch) noexcept
            : m_crossing(hatch),
              m_besideHatch(besideHatch)
        {
        }

        // For every frame the player is on foot. True once it is time, which is after ten seconds at the latest.
        [[nodiscard]] bool Advance(double elapsedMs, Vec3 player, Vec3 camera, Vec3 viewDir) noexcept;

        // On that spot, facing the player. When there is none yet, right by the player, on the side away from the way through.
        [[nodiscard]] Placement Place(Vec3 player) const noexcept;

    private:
        [[nodiscard]] bool HasRoomFor(Vec3 player) const noexcept;
        [[nodiscard]] Vec2 FindWayOff(Vec3 player) const noexcept;

        Vec3                m_crossing{};
        std::optional<Vec3> m_besideHatch{};
        std::optional<Vec3> m_spot{};
        double              m_waitedMs{ 0.0 };
    };

    // Rotates world-space linear velocity XY by Creation Engine clockwise yaw (preserves Z).
    [[nodiscard]] Vec3 RotateVelocityXY(Vec3 vel, float deltaYawRad) noexcept;

    // Matches Starfield's SimpleOpenClose*_Load.agx ship bay graphs and returns the uncropped SimpleOpenClose01.agx path.
    [[nodiscard]] const char* ResolveRedirectedShipDoorGraphPath(const char* path) noexcept;
}
