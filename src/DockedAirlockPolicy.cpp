#include "DockedAirlockPolicy.h"

#include "HatchMath.h"

#include <cmath>

namespace OSF::Seamless
{
    namespace
    {
        constexpr float kHalfWidthMeters = 0.60f;  // of what has to be free, which is less than the liner is wide
        constexpr float kEndMarginMeters = 0.10f;  // the room's far end is a closed door
        constexpr float kLandingMeters = 0.80f;    // in front of the outer door
        constexpr float kRoomHalfWidthMeters = 1.10f;
        constexpr float kRoomHeightMeters = 2.70f;

        // Floors and doors. The docking door itself is animated, and so are some floors.
        [[nodiscard]] constexpr bool IsFloorLayer(std::uint8_t layer) noexcept
        {
            return layer == 1u || layer == 2u;
        }

        [[nodiscard]] float FarEndOf(const DockingDoorPlace& door) noexcept
        {
            return door.metersToOuterDoor - kAirlockLengthMeters + kEndMarginMeters;
        }
    }

    Vec3 DockingDoorPlace::At(float into, float sideways, float up) const noexcept
    {
        return PlaceFrom(pos, yaw, { -into, sideways, up });
    }

    Vec3 DockingDoorPlace::Measure(const Vec3& point) const noexcept
    {
        const Vec3 offset = RotateVelocityXY({ point.x - pos.x, point.y - pos.y, point.z - pos.z }, -yaw);
        return { -offset.x, offset.y, offset.z };
    }

    Vec3 AirlockFrame::ToWorld(const Vec3& local) const noexcept
    {
        return PlaceFrom(outerDoor, yaw, local);
    }

    Vec3 AirlockFrame::ToLocal(const Vec3& world) const noexcept
    {
        return RotateVelocityXY({ world.x - outerDoor.x, world.y - outerDoor.y, world.z - outerDoor.z }, -yaw);
    }

    bool AirlockFrame::Holds(const Vec3& world, float marginMeters) const noexcept
    {
        constexpr float kLeafMeters = 0.60f;  // the door folds to this side
        const Vec3      local = ToLocal(world);
        const float     along = side == AirlockSide::kShip ? local.y : -local.y;
        return std::fabs(local.x) <= kRoomHalfWidthMeters + marginMeters && along >= -kLeafMeters - marginMeters &&
               along <= kAirlockLengthMeters + marginMeters && local.z >= -0.5f - marginMeters && local.z <= kRoomHeightMeters + marginMeters;
    }

    AirlockFrame PlaceAirlock(AirlockSide side, const DockingDoorPlace& door, float deckZ) noexcept
    {
        const float quarter = side == AirlockSide::kShip ? AirlockPlugin::kQuarterTurn : -AirlockPlugin::kQuarterTurn;
        Vec3        outerDoor = door.At(door.metersToOuterDoor, 0.0f, 0.0f);
        outerDoor.z = deckZ;
        return { .outerDoor = outerDoor, .yaw = WrapAnglePi(door.yaw + quarter), .side = side };
    }

    std::string_view ToString(BerthProblem problem) noexcept
    {
        switch (problem) {
        case BerthProblem::kNoFloor:
            return "no floor";
        case BerthProblem::kUnevenFloor:
            return "the floor is not level where the door goes";
        case BerthProblem::kFloorTooFar:
            return "the floor is too far above or below the docking door";
        case BerthProblem::kBump:
            return "something stands out of the floor";
        case BerthProblem::kHole:
            return "the floor has a hole";
        case BerthProblem::kBlocked:
            return "something is in the way";
        case BerthProblem::kPassageway:
            return "a door, ladder or hatch is in the way";
        }
        return "unknown";
    }

    std::vector<Ray> AimAtDeck(const DockingDoorPlace& door)
    {
        constexpr float  kAboveMeters = 1.0f;
        constexpr float  kBelowMeters = 0.4f;
        std::vector<Ray> rays;
        for (const float into : { -0.30f, -0.15f, 0.0f, 0.15f, 0.30f }) {
            for (const float sideways : { -0.60f, -0.30f, 0.0f, 0.30f, 0.60f }) {
                const float at = door.metersToOuterDoor + into;
                rays.push_back({ door.At(at, sideways, kAboveMeters), door.At(at, sideways, -kBelowMeters) });
            }
        }
        return rays;
    }

    std::expected<float, BerthProblem> ReadDeck(std::span<const RayResult> hits, float doorZ) noexcept
    {
        constexpr float kFlatNormalZ = 0.985f;
        constexpr float kSameLevelMeters = 0.001f;
        constexpr float kMostUnevenMeters = 0.006f;  // The Clinic has plates of 4.85 mm with gaps between them
        constexpr float kMostToDoorMeters = 0.150f;  // 84 mm in a HopeTech spine
        constexpr int   kFewestAtTop = 3;

        if (hits.empty() || !std::ranges::all_of(hits, &RayResult::has_value)) {
            return std::unexpected{ BerthProblem::kNoFloor };
        }
        float top = hits.front()->point.z;
        float bottom = top;
        for (const auto& hit : hits) {
            if (!std::isfinite(hit->point.z) || !IsFloorLayer(hit->layer) || hit->normal.z < kFlatNormalZ) {
                return std::unexpected{ BerthProblem::kUnevenFloor };
            }
            top = (std::max)(top, hit->point.z);
            bottom = (std::min)(bottom, hit->point.z);
        }
        const auto atTop = std::ranges::count_if(hits, [&](const RayResult& hit) { return top - hit->point.z <= kSameLevelMeters; });
        if (atTop < kFewestAtTop || top - bottom > kMostUnevenMeters) {
            return std::unexpected{ BerthProblem::kUnevenFloor };
        }
        if (std::fabs(top - doorZ) > kMostToDoorMeters) {
            return std::unexpected{ BerthProblem::kFloorTooFar };
        }
        return top;
    }

    std::vector<Ray> AimAtFloor(const DockingDoorPlace& door, float deckZ)
    {
        constexpr float  kStepMeters = 0.10f;  // the cable covers of The Den are 0.085 wide at the top and 0.23 at the bottom
        constexpr float  kAboveMeters = 1.80f;
        constexpr float  kBelowMeters = 0.05f;
        const float      deck = deckZ - door.pos.z;
        std::vector<Ray> rays;
        for (float into = FarEndOf(door); into <= door.metersToOuterDoor + kLandingMeters; into += kStepMeters) {
            for (const float sideways : { -kHalfWidthMeters, -0.30f, 0.0f, 0.30f, kHalfWidthMeters }) {
                rays.push_back({ door.At(into, sideways, deck + kAboveMeters), door.At(into, sideways, deck - kBelowMeters) });
            }
        }
        return rays;
    }

    std::optional<BerthProblem> ReadFloor(std::span<const RayResult> hits, float deckZ) noexcept
    {
        constexpr float kHighestBumpMeters = 0.025f;  // HopeTech and Taiyo floors have rims of 20 mm
        constexpr float kMostMissing = 0.05f;         // between the plates of a floor

        if (std::ranges::any_of(hits, [&](const RayResult& hit) { return hit && hit->point.z > deckZ + kHighestBumpMeters; })) {
            return BerthProblem::kBump;
        }
        const auto missing = std::ranges::count_if(hits, [](const RayResult& hit) { return !hit; });
        if (static_cast<float>(missing) > kMostMissing * static_cast<float>(hits.size())) {
            return BerthProblem::kHole;
        }
        return std::nullopt;
    }

    std::vector<Ray> AimAlongRoom(const DockingDoorPlace& door, float deckZ)
    {
        constexpr float  kLowestMeters = 0.40f;
        constexpr float  kHighestMeters = 1.80f;  // Silent Runner has 1.94
        constexpr float  kStepUpMeters = 0.20f;
        constexpr float  kStepSidewaysMeters = 0.15f;
        constexpr int    kHeights = static_cast<int>((kHighestMeters - kLowestMeters) / kStepUpMeters + 1.5f);
        constexpr int    kColumns = static_cast<int>(2.0f * kHalfWidthMeters / kStepSidewaysMeters + 1.5f);
        const float      deck = deckZ - door.pos.z;
        std::vector<Ray> rays;
        for (int row = 0; row < kHeights; ++row) {
            for (int column = 0; column < kColumns; ++column) {
                const float up = deck + kLowestMeters + static_cast<float>(row) * kStepUpMeters;
                const float sideways = -kHalfWidthMeters + static_cast<float>(column) * kStepSidewaysMeters;
                const Vec3  front = door.At(door.metersToOuterDoor + kLandingMeters, sideways, up);
                const Vec3  back = door.At(FarEndOf(door), sideways, up);
                // Both ways, because a ray does not hit what it starts in.
                rays.push_back({ front, back });
                rays.push_back({ back, front });
            }
        }
        return rays;
    }

    bool IsCutOff(const DockingDoorPlace& door, const Passageway& passageway) noexcept
    {
        constexpr float kRoomStartMeters = 0.55f;
        constexpr float kRoomEndMeters = 5.60f;  // with a step in front of its outer door
        const Vec3      at = door.Measure(passageway.pos);
        const Vec3      size{ passageway.boundMax.x - passageway.boundMin.x, passageway.boundMax.y - passageway.boundMin.y,
            passageway.boundMax.z - passageway.boundMin.z };

        if (IsLadderOrHatch(passageway.baseFormId)) {
            // A ladder can start one or more decks below.
            constexpr float kLadderMeters = 2.0f;
            constexpr float kHeadroomMeters = 2.5f;
            const float     reach = (std::max)(size.x, size.y) / 2.0f;
            const float     halfWidth = passageway.baseFormId == kDoubleHatch ? 4.3f : kLadderMeters + reach;
            return at.x > kRoomStartMeters - reach && at.x < kRoomEndMeters + reach && std::fabs(at.y) < halfWidth &&
                   at.z + passageway.boundMin.z < kHeadroomMeters && at.z + passageway.boundMax.z > -0.5f;
        }
        // The side doors of the first hab stand 3.5 to 3.75 m from its middle. The way to them goes through where the room is.
        // Lockers have doors too, but smaller ones.
        constexpr float kSideDoorMeters = 4.3f;
        constexpr float kSameDeckMeters = 1.5f;
        constexpr float kDoorwayWidthMeters = 1.2f;
        constexpr float kDoorwayHeightMeters = 1.9f;
        return at.x > kRoomStartMeters && at.x < kRoomEndMeters && std::fabs(at.y) < kSideDoorMeters && std::fabs(at.z) < kSameDeckMeters &&
               (std::max)(size.x, size.y) >= kDoorwayWidthMeters && size.z >= kDoorwayHeightMeters;
    }

    bool IsLookingAtRoom(const AirlockFrame& frame, const Vec3& viewPos, const Vec3& viewDir) noexcept
    {
        constexpr float kFarMeters = 12.0f;
        constexpr float kHalfViewCosine = 0.5f;  // 60 degrees
        const auto      isInView = [&](const Vec3& local) {
            const Vec3  point = frame.ToWorld(local);
            const Vec3  to{ point.x - viewPos.x, point.y - viewPos.y, point.z - viewPos.z };
            const float distance = std::hypot(to.x, to.y, to.z);
            return distance < kFarMeters && to.x * viewDir.x + to.y * viewDir.y + to.z * viewDir.z > kHalfViewCosine * distance;
        };
        // From close by, an end of the room can be in view while its middle is not.
        const float farEnd = frame.side == AirlockSide::kShip ? kAirlockLengthMeters : -kAirlockLengthMeters;
        if (isInView({ 0.0f, farEnd / 2.0f, kRoomHeightMeters / 2.0f })) {
            return true;
        }
        for (const float x : { -kRoomHalfWidthMeters, kRoomHalfWidthMeters }) {
            for (const float y : { 0.0f, farEnd }) {
                if (isInView({ x, y, 0.0f }) || isInView({ x, y, kRoomHeightMeters })) {
                    return true;
                }
            }
        }
        return false;
    }

    std::optional<BerthSurvey::Result> BerthSurvey::Add(const Result& result) noexcept
    {
        constexpr float kSameMeters = 0.0005f;
        constexpr int   kEnough = 3;
        constexpr int   kEnoughWithoutFloor = 20;  // it may still be loading

        const bool isSame = m_last && m_last->has_value() == result.has_value() &&
                            (result ? std::fabs(**m_last - *result) <= kSameMeters : m_last->error() == result.error());
        m_same = isSame ? m_same + 1 : 1;
        m_last = result;
        const bool isWaiting = !result && result.error() == BerthProblem::kNoFloor;
        return m_same >= (isWaiting ? kEnoughWithoutFloor : kEnough) ? m_last : std::nullopt;
    }
}
