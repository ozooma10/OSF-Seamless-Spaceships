#pragma once

#include "DoorwayMath.h"

#include <array>
#include <optional>

// The ladder shaft of a landing bay, from the hatch in the bay's ceiling up to the one in the ship's floor. The two are in
// different cells, so a place outside is given in the world's coordinates and one inside in those of the ship's interior.
// Engine-free.
namespace OSF::Seamless
{
    // The ladder in both hatch models. The distances are from the middle of the hatch.
    inline constexpr float kHatchToLadderMeters = 0.79f;  // to its middle
    inline constexpr float kLadderNearestMeters = 0.63f;
    inline constexpr float kLadderFarthestMeters = 1.12f;
    inline constexpr float kLadderHalfWidthMeters = 0.50f;

    struct HatchPlace
    {
        Vec3  pos{};
        float yaw{ 0.0f };
        Vec3  landing{};  // where the game puts whoever comes through the other hatch
    };

    struct HatchEnd
    {
        Vec3  pos{};
        float yaw{ 0.0f };
        Vec2  right{};
        Vec2  ahead{};    // towards the ladder
        Vec3  landing{};  // a spot beside the hatch
    };

    struct HatchShaft
    {
        HatchEnd outside{};
        HatchEnd inside{};
        float    height{ 0.0f };

        [[nodiscard]] const HatchEnd& End(bool isInside) const noexcept { return isInside ? inside : outside; }
    };

    // The interior of a landed ship has its heights from the ship's own. Nothing if the hatches are not one above the other.
    [[nodiscard]] std::optional<HatchShaft> BuildHatchShaft(const HatchPlace& outside, const HatchPlace& inside, float shipZ) noexcept;

    [[nodiscard]] float MetersAboveFoot(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept;
    // To the side, from the middle of the hatch.
    [[nodiscard]] float MetersFromHatch(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept;

    // The way from one side to the other, with the hatch the player leaves as door A.
    [[nodiscard]] DoorwayFrame BuildHatchFrame(const HatchShaft& shaft, bool toInside) noexcept;
    // The same spot of the shaft as seen from the other side.
    [[nodiscard]] Vec3         CarryAcrossShaft(const HatchShaft& shaft, Vec3 pos, bool toInside) noexcept;

    // No one floats over the hole in the floor at the top, so this far from the middle of the hatch counts as beside it.
    [[nodiscard]] constexpr bool IsBesideHatch(float metersFromHatch) noexcept
    {
        return metersFromHatch >= 0.75f;
    }

    // Whether the hatch would hit the player on its way shut.
    [[nodiscard]] bool IsInHatchsWay(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept;
    // Whether they are in the hole, or above it with nothing but the open hatch below.
    [[nodiscard]] bool IsInShaft(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept;
    // Whether the open hatch should shut behind the player, who must not be in its way. openSec is since they last were.
    [[nodiscard]] bool ShouldShutHatch(
        const HatchShaft& shaft, Vec3 pos, bool isInside, float openSec, bool keepOpenWhileNearShip) noexcept;

    // Whether somebody has to pass the roof around the hatch, which is one collision object with the walls of the bay, and on
    // the Hope 4 with its floor. So that has to be back before anybody gets off at the foot.
    [[nodiscard]] bool IsUpInShaft(float metersAboveFoot, bool wasUp) noexcept;
    // The same for somebody who is not on the ladder but jumps, boosts or falls through the hatch.
    [[nodiscard]] bool IsPassingBayRoof(const HatchShaft& shaft, Vec3 pos, bool isInside, float speedUp, bool wasPassing) noexcept;

    // Where they come out on the other side, once they are more than halfway there. On the way up that has to be higher than a
    // jump from the floor goes, or a hop below the hatch would take them in and right back out.
    [[nodiscard]] std::optional<Vec3> FindFreeCrossing(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept;

    // Whether the player stands far enough from the ladder for it to turn solid.
    [[nodiscard]] bool IsClearOfLadder(const HatchShaft& shaft, Vec3 pos, bool isInside) noexcept;
    [[nodiscard]] bool IsClearOfLadder(Vec3 hatchPos, float hatchYaw, Vec3 pos) noexcept;

    // Whether the player is on the side of the rungs, for a ladder that stands free.
    [[nodiscard]] bool IsInFrontOfLadder(Vec3 hatchPos, float hatchYaw, Vec3 pos) noexcept;

    // Whether the player stands at the open hatch and looks at its ladder or its opening.
    [[nodiscard]] bool IsLookingAtLadder(const HatchShaft& shaft, Vec3 pos, bool isInside, Vec3 viewPos, Vec3 viewDir) noexcept;

    // The game hangs the prompt of the hatch outside from the middle of its lid. This is a spot on the ladder instead, for
    // when the lid is not in front of the camera. Nothing for any other prompt.
    [[nodiscard]] std::optional<Vec3> FindLadderPromptSpot(const HatchShaft& shaft, Vec3 promptPos) noexcept;

    // A collision body's transform: three columns of axes and one with the position, each four floats long.
    using BodyTransform = std::array<float, 16>;

    // Lid and ladder are one body. Turned half around the ladder, the ladder stays where it is and the lid leaves the hole.
    [[nodiscard]] BodyTransform TurnHalfAroundLadder(const BodyTransform& hatchBody) noexcept;

    // A point that is offset to the right, ahead and up from another one.
    [[nodiscard]] Vec3 PlaceFrom(Vec3 origin, float yaw, Vec3 offset) noexcept;
}
