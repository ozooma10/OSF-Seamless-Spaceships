#include "BayHullSearch.h"
#include "LandedApproach.h"
#include "ShipPolicy.h"
#include "TestHarness.h"
#include "TransitionCellRefDeferral.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace OSF::Seamless;
using OSF::Seamless::Tests::Near;

namespace
{
    LandedShipProbe MakeValidLandedProbe(ShipTransitionDirection dir)
    {
        LandedShipProbe p{};
        p.direction = dir;
        p.shipRefValid = true;
        p.shipHas3D = true;
        p.shipIsLanded = true;
        p.shipIsInExterior = true;
        p.shipParentCellExteriorAttached = true;
        p.shipWorldSpaceFormId = 0x00012345u;
        p.tesWorldSpaceFormId = 0x00012345u;
        p.destGridCellAttached = true;
        p.tesExteriorCenterMatches = true;

        if (dir == ShipTransitionDirection::kBoardDoor || dir == ShipTransitionDirection::kBoardCockpit) {
            p.playerInExterior = true;
            p.destIsSpaceshipInterior = true;
            p.hasTargetFurnHandle = (dir == ShipTransitionDirection::kBoardCockpit);
        } else {
            p.playerInSpaceshipInterior = true;
            p.linkedDoorInSpaceshipExterior = (dir == ShipTransitionDirection::kExitDoor);
        }
        return p;
    }

    constexpr std::uint32_t kSourceShip = 0x00012894u;
    constexpr std::uint32_t kDestShip = 0xFF001234u;
    constexpr std::uint32_t kOtherShip = 0xFF005678u;

    // The ship on the other side did the docking, so only that one names its partner.
    DockedShipProbe MakeValidDockedProbe(ShipTransitionDirection dir)
    {
        DockedShipProbe p{};
        p.direction = dir;
        p.sourceShipFormId = kSourceShip;
        p.destShipFormId = kDestShip;
        p.destDockedToFormId = kSourceShip;
        p.shipHas3D = true;
        p.shipInSpace = true;
        p.sourceIsSpaceshipInterior = true;
        p.destIsSpaceshipInterior = true;
        p.hasTargetFurnHandle = (dir == ShipTransitionDirection::kDockedReturnCockpit);
        return p;
    }
}

void TestCellClassification()
{
    CHECK(ClassifyCellFlagsAndSubtype(0x0000u, false, 0u) == InteriorCellKind::kNotInterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, false, 0u) == InteriorCellKind::kStandardInterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, true, 4u) == InteriorCellKind::kStandardInterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, true, 5u) == InteriorCellKind::kSpaceshipDungeon);
    CHECK(ClassifyCellFlagsAndSubtype(0x8001u, true, 1u) == InteriorCellKind::kSpaceshipInterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, true, 1u) == InteriorCellKind::kSpaceshipExterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x4001u, true, 0u) == InteriorCellKind::kSpaceCell);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, true, 2u) == InteriorCellKind::kSpaceCell);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, true, 3u) == InteriorCellKind::kPackInStorage);
}

void TestLandedShipEligibility()
{
    ShipTransitionConfig cfg{};

    for (auto dir : { ShipTransitionDirection::kBoardDoor, ShipTransitionDirection::kBoardCockpit,
                      ShipTransitionDirection::kExitDoor, ShipTransitionDirection::kExitCockpit }) {
        const auto res = EvaluateLandedShipEligibility(MakeValidLandedProbe(dir), cfg);
        CHECK(res.eligible);
        CHECK(res.reason == ShipRejectReason::kEligible);
    }

    // Each of these alone keeps the player from crossing without a loading screen, by the ways it applies to
    using enum ShipTransitionDirection;
    struct Refusal
    {
        void (*change)(LandedShipProbe&);
        ShipRejectReason                     reason;
        std::vector<ShipTransitionDirection> ways{ kBoardDoor, kBoardCockpit, kExitDoor, kExitCockpit };
    };
    const std::vector<ShipTransitionDirection> doors{ kBoardDoor, kExitDoor };
    const std::vector<ShipTransitionDirection> waysIn{ kBoardDoor, kBoardCockpit };
    const std::vector<ShipTransitionDirection> waysOut{ kExitDoor, kExitCockpit };
    const Refusal                              refusals[]{
        { [](auto& p) { p.spaceshipEditorOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.loadingMenuOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.faderMenuOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.dialogueMenuOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.loadingScreenActive = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.playerInSpaceCombat = true; }, ShipRejectReason::kPlayerBusyOrSpaceCombat },
        { [](auto& p) { p.playerDead = true; }, ShipRejectReason::kPlayerBusyOrSpaceCombat },
        { [](auto& p) { p.playerInDialogue = true; }, ShipRejectReason::kPlayerBusyOrSpaceCombat, doors },
        { [](auto& p) { p.doorBarred = true; }, ShipRejectReason::kDoorLockedOrFlagged, doors },
        { [](auto& p) { p.hasTransitionCell = true; }, ShipRejectReason::kDoorLockedOrFlagged, doors },
        { [](auto& p) { p.hasNativeNoFade = true; }, ShipRejectReason::kDoorLockedOrFlagged, doors },
        { [](auto& p) { p.playerInExterior = false; }, ShipRejectReason::kInvalidCellKind, waysIn },
        { [](auto& p) { p.destIsSpaceshipInterior = false; }, ShipRejectReason::kInvalidCellKind, waysIn },
        { [](auto& p) { p.hasTargetFurnHandle = false; }, ShipRejectReason::kInvalidCellKind, { kBoardCockpit } },
        { [](auto& p) { p.playerInSpaceshipInterior = false; }, ShipRejectReason::kInvalidCellKind, waysOut },
        { [](auto& p) { p.linkedDoorInSpaceshipExterior = false; }, ShipRejectReason::kInvalidCellKind, { kExitDoor } },
        { [](auto& p) { p.shipRefValid = false; }, ShipRejectReason::kShipInvalidOrDisabled },
        { [](auto& p) { p.shipDisabledOrDeleted = true; }, ShipRejectReason::kShipInvalidOrDisabled },
        { [](auto& p) { p.shipHas3D = false; }, ShipRejectReason::kShipInvalidOrDisabled },
        { [](auto& p) { p.shipInSpace = true; }, ShipRejectReason::kShipInSpace },
        { [](auto& p) { p.shipDocked = true; }, ShipRejectReason::kShipDocked },
        { [](auto& p) { p.shipIsLanded = false; }, ShipRejectReason::kShipNotLanded },
        { [](auto& p) { p.shipIsInExterior = false; }, ShipRejectReason::kShipNotInExterior },
        { [](auto& p) { p.shipParentCellExteriorAttached = false; }, ShipRejectReason::kExteriorNotAlive },
        { [](auto& p) { p.tesWorldSpaceFormId = 0x00099999u; }, ShipRejectReason::kExteriorNotAlive },
        { [](auto& p) { p.shipWorldSpaceFormId = p.tesWorldSpaceFormId = 0u; }, ShipRejectReason::kExteriorNotAlive },
        { [](auto& p) { p.destGridCellAttached = false; }, ShipRejectReason::kDestGridNotAttached, waysOut },
        { [](auto& p) { p.tesExteriorCenterMatches = false; }, ShipRejectReason::kDestGridNotAttached, waysOut },
    };
    for (const auto way : { kBoardDoor, kBoardCockpit, kExitDoor, kExitCockpit }) {
        for (const auto& refusal : refusals) {
            auto p = MakeValidLandedProbe(way);
            refusal.change(p);
            const bool applies = std::ranges::contains(refusal.ways, way);
            CHECK(EvaluateLandedShipEligibility(p, cfg).reason == (applies ? refusal.reason : ShipRejectReason::kEligible));
        }
        auto off = cfg;
        off.landedEnabled = false;
        CHECK(EvaluateLandedShipEligibility(MakeValidLandedProbe(way), off).reason == ShipRejectReason::kDisabled);
    }

    // Neither no way at all nor that of a docked ship
    for (const auto way : { kNone, kDockedBoardDoor, kDockedReturnCockpit }) {
        auto p = MakeValidLandedProbe(kBoardDoor);
        p.direction = way;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kInvalidCellKind);
    }
}

void TestDockedShipEligibility()
{
    using enum ShipTransitionDirection;
    CHECK(ResolveDockedDirection(kDockedBoardDoor, false) == kDockedBoardDoor);
    CHECK(ResolveDockedDirection(kDockedBoardDoor, true) == kDockedReturnDoor);
    CHECK(ResolveDockedDirection(kDockedBoardCockpit, true) == kDockedBoardCockpit);
    CHECK(ResolveDockedDirection(kDockedReturnCockpit, false) == kDockedReturnCockpit);

    ShipTransitionConfig cfg{};

    for (auto dir : { ShipTransitionDirection::kDockedBoardDoor, ShipTransitionDirection::kDockedBoardCockpit,
                      ShipTransitionDirection::kDockedReturnDoor, ShipTransitionDirection::kDockedReturnCockpit }) {
        const auto res = EvaluateDockedShipEligibility(MakeValidDockedProbe(dir), cfg);
        CHECK(res.eligible);
        CHECK(res.reason == ShipRejectReason::kEligible);
    }

    // Each of these alone leaves the player to the game and its loading screen, by the ways it applies to
    struct Refusal
    {
        void (*change)(DockedShipProbe&);
        ShipRejectReason                     reason;
        std::vector<ShipTransitionDirection> ways{ kDockedBoardDoor, kDockedBoardCockpit, kDockedReturnDoor, kDockedReturnCockpit };
    };
    // Into the pilot seat of the own ship is the only way that no door leads.
    const std::vector<ShipTransitionDirection> byDoor{ kDockedBoardDoor, kDockedBoardCockpit, kDockedReturnDoor };
    const Refusal                              refusals[]{
        { [](auto& p) { p.spaceshipEditorOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.loadingMenuOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.faderMenuOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.dialogueMenuOpen = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.loadingScreenActive = true; }, ShipRejectReason::kBlockingUiOpen },
        { [](auto& p) { p.playerInSpaceCombat = true; }, ShipRejectReason::kPlayerBusyOrSpaceCombat },
        { [](auto& p) { p.playerDead = true; }, ShipRejectReason::kPlayerBusyOrSpaceCombat },
        { [](auto& p) { p.playerInDialogue = true; }, ShipRejectReason::kPlayerBusyOrSpaceCombat },
        { [](auto& p) { p.doorBarred = true; }, ShipRejectReason::kDoorLockedOrFlagged, byDoor },
        { [](auto& p) { p.hasTransitionCell = true; }, ShipRejectReason::kDoorLockedOrFlagged, byDoor },
        { [](auto& p) { p.hasNativeNoFade = true; }, ShipRejectReason::kDoorLockedOrFlagged, byDoor },
        { [](auto& p) { p.hasTargetFurnHandle = false; }, ShipRejectReason::kInvalidCellKind, { kDockedReturnCockpit } },
        // An interior that the game unloads space for
        { [](auto& p) { p.sourceIsSpaceshipInterior = false; }, ShipRejectReason::kInvalidCellKind },
        { [](auto& p) { p.destIsSpaceshipInterior = false; }, ShipRejectReason::kInvalidCellKind },
        { [](auto& p) { p.shipDisabledOrDeleted = true; }, ShipRejectReason::kShipInvalidOrDisabled },
        { [](auto& p) { p.shipHas3D = false; }, ShipRejectReason::kShipInvalidOrDisabled },
        { [](auto& p) { p.shipLanded = true; }, ShipRejectReason::kShipLanded },
        { [](auto& p) { p.shipInSpace = false; }, ShipRejectReason::kShipNotInSpace },
    };
    for (const auto way : { kDockedBoardDoor, kDockedBoardCockpit, kDockedReturnDoor, kDockedReturnCockpit }) {
        for (const auto& refusal : refusals) {
            auto p = MakeValidDockedProbe(way);
            refusal.change(p);
            const bool applies = std::ranges::contains(refusal.ways, way);
            CHECK(EvaluateDockedShipEligibility(p, cfg).reason == (applies ? refusal.reason : ShipRejectReason::kEligible));
        }
        auto off = cfg;
        off.dockedEnabled = false;
        CHECK(EvaluateDockedShipEligibility(MakeValidDockedProbe(way), off).reason == ShipRejectReason::kDisabled);
    }

    // Neither no way at all nor that of a landed ship
    for (const auto way : { kNone, kBoardDoor, kExitCockpit }) {
        auto p = MakeValidDockedProbe(kDockedBoardDoor);
        p.direction = way;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kInvalidCellKind);
    }

    // Either of the two ships may be the one that names the other
    {
        auto p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.sourceDockedToFormId = kDestShip;
        CHECK(EvaluateDockedShipEligibility(p, cfg).eligible);
        p.destDockedToFormId = 0u;
        CHECK(EvaluateDockedShipEligibility(p, cfg).eligible);
    }

    // Two ships that are not docked to each other: not docked at all, or each to another ship
    {
        auto p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.destDockedToFormId = 0u;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kDockedPartnerMismatch);
        p.sourceDockedToFormId = kOtherShip;
        p.destDockedToFormId = kOtherShip;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kDockedPartnerMismatch);
    }

    // A side that belongs to no ship
    {
        auto p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.destShipFormId = 0u;
        p.destDockedToFormId = 0u;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kDockedPartnerMismatch);

        p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.sourceShipFormId = 0u;
        p.destDockedToFormId = 0u;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kDockedPartnerMismatch);
    }

    // A station's own doors, also while a ship is docked to it
    {
        auto p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.destShipFormId = kSourceShip;
        p.sourceDockedToFormId = kOtherShip;
        p.destDockedToFormId = kOtherShip;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kDockedPartnerMismatch);
    }
}

void TestShipDoorGeometryAndWalkThroughPolicy()
{
    // Geometry classes
    CHECK(ClassifyShipDoorGeometry(0x001721E1u) == ShipDoorGeometryClass::kHorizontalLandingBay);
    CHECK(ClassifyShipDoorGeometry(0x001FCA00u) == ShipDoorGeometryClass::kHorizontalLandingBay);
    CHECK(ClassifyShipDoorGeometry(0x0016C025u) == ShipDoorGeometryClass::kHorizontalLandingBay);
    CHECK(ClassifyShipDoorGeometry(0x001FCA01u) == ShipDoorGeometryClass::kHorizontalLandingBay);
    CHECK(ClassifyShipDoorGeometry(0x00169FABu) == ShipDoorGeometryClass::kStaticPlugDockingDoor);
    CHECK(ClassifyShipDoorGeometry(0x00144F85u) == ShipDoorGeometryClass::kVerticalLadderHatch);
    CHECK(ClassifyShipDoorGeometry(0x00010825u) == ShipDoorGeometryClass::kStarbornSpecial);
    CHECK(ClassifyShipDoorGeometry(0x00012345u) == ShipDoorGeometryClass::kUnknown);

    // Each door is listed once, and has a doorway exactly when the player can walk through it
    for (const auto& type : kShipDoorTypes) {
        CHECK(std::ranges::count(kShipDoorTypes, type.baseFormId, &ShipDoorType::baseFormId) == 1);
        CHECK(IsOpenableHorizontalShipDoor(type.baseFormId) == (type.doorway.thinAxis != DoorThinAxis::kNone));
    }

    // Load-time AnimGraph redirect policy
    CHECK(ShouldRedirectShipDoorAnimGraph(0x001721E1u, true, true));
    CHECK(!ShouldRedirectShipDoorAnimGraph(0x001721E1u, false, true));
    CHECK(!ShouldRedirectShipDoorAnimGraph(0x00144F85u, true, true));
    CHECK(!ShouldRedirectShipDoorAnimGraph(0x00169FABu, true, true));

    // Stroud uncut outer hull shell identification and horizontal bay hull catalog invariants
    const BayHullCatalog vanilla;
    for (const auto base : { 0x001A1D8Eu, 0x001A1D8Fu }) {
        const auto* const hull = vanilla.Find(base);
        CHECK(hull && hull->kind == HorizontalBayHullKind::kUncutOuterShell);
    }
    for (const auto base : { 0x00224812u, 0x00224808u }) {
        const auto* const hull = vanilla.Find(base);
        CHECK(hull && hull->kind == HorizontalBayHullKind::kOpenDoorway);
    }
    CHECK(!vanilla.Find(0x001721E1u));
    CHECK(!vanilla.Find(0u));
    CHECK(!vanilla.Find(0x3BB9u));

    for (std::size_t i = 0u; i < kHorizontalBayHulls.size(); ++i) {
        const auto& hull = kHorizontalBayHulls[i];
        CHECK(hull.localFormId != 0u);
        CHECK(hull.kind != HorizontalBayHullKind::kUnknown);
        CHECK(hull.halfExtentMeters > 0.0f);
        CHECK(hull.minDoorDeltaZ < hull.maxDoorDeltaZ);
        const float height = (std::max)(std::abs(hull.minDoorDeltaZ), std::abs(hull.maxDoorDeltaZ));
        CHECK(std::hypot(hull.halfExtentMeters, height, 0.75f) <= kBayHullSearchRadiusMeters);
        for (std::size_t j = i + 1u; j < kHorizontalBayHulls.size(); ++j) {
            CHECK(!(hull.plugin == kHorizontalBayHulls[j].plugin &&
                    hull.localFormId == kHorizontalBayHulls[j].localFormId));
        }
    }
    const auto countKind = [](std::string_view plugin, HorizontalBayHullKind kind) {
        return std::ranges::count_if(kHorizontalBayHulls, [&](const HorizontalBayHullSpec& h) {
            return h.plugin == plugin && h.kind == kind;
        });
    };
    CHECK(countKind("", HorizontalBayHullKind::kOpenDoorway) == 2);
    CHECK(countKind("", HorizontalBayHullKind::kUncutOuterShell) == 2);
    CHECK(countKind("stroudpremiumedition.esm", HorizontalBayHullKind::kUncutInteriorWall) == 2);
    CHECK(countKind("MatilijasAerospace.esm", HorizontalBayHullKind::kOpenDoorway) == 5);
    CHECK(countKind("MatilijasAerospace.esm", HorizontalBayHullKind::kUncutInteriorWall) == 5);
    CHECK(countKind("VaruunTechnicalInstituteShipHabs.esm", HorizontalBayHullKind::kUncutOuterShell) == 2);
    CHECK(countKind("dpaerospace.esm", HorizontalBayHullKind::kOpenDoorway) == 1);

    // A bay that is not in the table can have a wall behind its door, so it is never held open.
    CHECK(CanWalkThroughBay(HorizontalBayHullKind::kOpenDoorway));
    CHECK(CanWalkThroughBay(HorizontalBayHullKind::kUncutOuterShell));
    CHECK(!CanWalkThroughBay(HorizontalBayHullKind::kUncutInteriorWall));
    CHECK(!CanWalkThroughBay(HorizontalBayHullKind{}));

    // Horizontal landing bay walk-through eligibility
    ShipTransitionConfig            cfg{};
    ShipWalkThroughEligibilityInput in{};
    in.direction = ShipTransitionDirection::kBoardDoor;
    in.pluginEnabled = true;
    in.baseShipEligible = true;
    in.shipSubSceneAlreadyMounted = false;
    in.doorABaseFormId = 0x001721E1u;
    in.doorBBaseFormId = 0x001FCA00u;
    in.availPhysMB = 8192u;

    auto res = EvaluateShipWalkThroughEligibility(in, cfg);
    CHECK(res.eligible);

    // No bay is held open in a fight, neither from outside nor from inside
    in.playerInCombat = true;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kPlayerInCombat);
    in.direction = ShipTransitionDirection::kExitDoor;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kPlayerInCombat);
    in.direction = ShipTransitionDirection::kBoardDoor;
    in.playerInCombat = false;

    // Low RAM blocks cold pre-mount, but already-mounted succeeds
    in.availPhysMB = 512u;
    res = EvaluateShipWalkThroughEligibility(in, cfg);
    CHECK(!res.eligible);
    CHECK(res.reason == ShipWalkThroughRejectReason::kLowMemoryForShipPreMount);

    in.shipSubSceneAlreadyMounted = true;
    res = EvaluateShipWalkThroughEligibility(in, cfg);
    CHECK(res.eligible);

    // A lone ladder hatch, docking plugs, Starborn doors and docked airlocks stay instant
    in.doorABaseFormId = 0x00144F85u;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kVerticalLadderHatch);
    in.doorABaseFormId = 0x00169FABu;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kStaticPlugDockingDoor);
    in.doorABaseFormId = 0x00010825u;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kStarbornSpecialDoor);
    in.doorABaseFormId = 0x001721E1u;
    in.direction = ShipTransitionDirection::kDockedBoardDoor;
    CHECK(!EvaluateShipWalkThroughEligibility(in, cfg).eligible);

    // Both docking hatches transfer immediately in either direction, even with landing bay ladders enabled.
    in.doorABaseFormId = kFormIdDockingHatchCeiling;
    in.doorBBaseFormId = kFormIdDockingHatchFloor;
    for (const auto direction : { ShipTransitionDirection::kDockedBoardDoor, ShipTransitionDirection::kDockedReturnDoor }) {
        in.direction = direction;
        CHECK(EvaluateDockedShipEligibility(MakeValidDockedProbe(direction), cfg).eligible);
        CHECK(!EvaluateShipWalkThroughEligibility(in, cfg).eligible);
        CHECK(!IsOpenableHorizontalShipDoor(in.doorABaseFormId));
        std::swap(in.doorABaseFormId, in.doorBBaseFormId);
    }

    // The player climbs through a ladder bay in both directions, but not in a fight, and each kind of bay has its own setting
    auto noWalkIn = cfg;
    noWalkIn.horizontalBayWalkThrough = false;
    CHECK(!EvaluateShipWalkThroughEligibility({ .direction = ShipTransitionDirection::kBoardDoor, .pluginEnabled = true, .baseShipEligible = true,
               .doorABaseFormId = 0x001721E1u, .doorBBaseFormId = 0x001FCA00u, .availPhysMB = 8192u }, noWalkIn).eligible);
    auto noLadder = cfg;
    noLadder.ladderHatchClimb = false;
    in.direction = ShipTransitionDirection::kBoardDoor;
    in.doorABaseFormId = kFormIdOutsideHatch;
    in.doorBBaseFormId = kFormIdInsideHatch;
    for (const auto direction : { ShipTransitionDirection::kBoardDoor, ShipTransitionDirection::kExitDoor }) {
        in.direction = direction;
        CHECK(EvaluateShipWalkThroughEligibility(in, cfg).eligible);
        CHECK(EvaluateShipWalkThroughEligibility(in, noWalkIn).eligible);
        CHECK(EvaluateShipWalkThroughEligibility(in, noLadder).reason == ShipWalkThroughRejectReason::kDisabledByConfig);
        in.playerInCombat = true;
        CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kPlayerInCombat);
        in.playerInCombat = false;
        std::swap(in.doorABaseFormId, in.doorBBaseFormId);
    }
    in.direction = ShipTransitionDirection::kBoardDoor;
    in.shipSubSceneAlreadyMounted = false;
    in.availPhysMB = 512u;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kLowMemoryForShipPreMount);

    // Deferred exit detach policy
    CHECK(ShouldDeferShipDetachOnExitReturn(cfg, true, true, 0x1234u));
    CHECK(!ShouldDeferShipDetachOnExitReturn(cfg, true, false, 0x1234u));
    CHECK(!ShouldDeferShipDetachOnExitReturn(cfg, true, true, 0u));
}

void TestBayDoorCallbacks()
{
    using enum BayHoldResult;

    // A blocked bay can reach HandleOpen directly. Both entries must shut it before
    // passing control to the teleport, even if the door has already finished opening.
    const auto check = [](DoorUse use, BayHoldResult hold, bool shouldPass, int expectedShuts) {
        int holds = 0;
        int shuts = 0;
        const bool pass = PrepareDoorTransition(use, [&] {
            ++holds;
            return hold;
        }, [&] {
            CHECK(holds == 1);
            ++shuts;
        });
        CHECK(pass == shouldPass);
        CHECK(shuts == expectedShuts);
        CHECK(holds == (use == DoorUse::kCrossing ? 0 : 1));
    };
    for (const auto use : { DoorUse::kActivate, DoorUse::kHandleOpen }) {
        check(use, kPassAtOnce, true, 1);
        check(use, kHeld, false, 0);
    }

    // An ordinary activation leaves travel to the game's callback. A committed walk
    // or climb must skip inspection entirely, even if a new hold would be possible.
    check(DoorUse::kActivate, kNotApplicable, false, 0);
    check(DoorUse::kHandleOpen, kNotApplicable, true, 0);
    check(DoorUse::kCrossing, kHeld, true, 0);
    check(DoorUse::kCrossing, kPassAtOnce, true, 0);

    // Between giving up the first door and watching the second, neither reference may start a new trip.
    constexpr OpenBayDoors crossing{ 1u, 2u, OpenBayDoors::Phase::kCrossing };
    const DoorwayFrame frame{ .valid = true, .nAIn = { 1.0f, 0.0f } };
    const Vec3 clear{ 2.0f, 0.0f, 0.0f };
    for (const auto doorId : { 1u, 2u }) {
        CHECK(crossing.Contains(doorId));
        CHECK(!crossing.HeldForOthers(doorId));
        CHECK(crossing.PlayerPress(doorId, frame, clear) == BayDoorPress::kKeepOpen);
    }
    CHECK(crossing.PlayerPress(3u, frame, {}) == BayDoorPress::kOtherDoor);
    CHECK(OpenBayDoors{}.PlayerPress(1u, {}, {}) == BayDoorPress::kOtherDoor);
}

void TestApproachPreMountAndHysteresis()
{
    ShipTransitionConfig      cfg{};
    ShipApproachPreMountInput in{};
    in.kind = ShipApproachPreMountKind::kLandedVerticalBay;
    in.distMeters = 12.0f;
    in.availPhysMB = 8192u;

    CHECK(EvaluateShipApproachPreMount(in).eligible);
    in.kind = ShipApproachPreMountKind::kLandedHorizontalBay;
    CHECK(EvaluateShipApproachPreMount(in).eligible);
    in.distMeters = 12.01f;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kOutOfTriggerRadius);
    in.distMeters = 10.0f;

    // Not in combat or a conversation, and not for a door that is locked or that a quest has blocked
    in.playerBusy = true;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kPlayerBusy);
    in.playerBusy = false;
    in.doorBarred = true;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kDoorLocked);
    in.doorBarred = false;

    in.kind = ShipApproachPreMountKind::kLandedVerticalBay;

    // Out of radius & low RAM
    in.distMeters = 22.0f;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kOutOfTriggerRadius);
    in.distMeters = 10.0f;
    in.availPhysMB = kPreMountMinFreeMB;
    CHECK(EvaluateShipApproachPreMount(in).eligible);
    in.availPhysMB = kPreMountMinFreeMB - 1u;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kLowMemory);

    // A landed ship left mounted with no owner is taken over in range, whatever memory is free. It costs none.
    CHECK(!EvaluateShipApproachPreMount(in).adopt);
    in.destAlreadyMounted = true;
    CHECK(EvaluateShipApproachPreMount(in).eligible);
    CHECK(EvaluateShipApproachPreMount(in).adopt);
    in.distMeters = 22.0f;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kOutOfTriggerRadius);
    // The engine mounts docked interiors itself, so those are never taken over
    in.kind = ShipApproachPreMountKind::kDockedBoardPartner;
    in.destIsStarstation = true;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kAlreadyMounted);
    in.destAlreadyMounted = false;

    // An unload waits for the interior to finish streaming in, but not forever
    CHECK(ShouldWaitForMountBeforeDetach(false, 1400.0));
    CHECK(!ShouldWaitForMountBeforeDetach(true, 1400.0));
    CHECK(!ShouldWaitForMountBeforeDetach(false, kMaxMountWaitMs));

    // Docked starstation accepts 45 m trigger radius
    in.kind = ShipApproachPreMountKind::kDockedBoardPartner;
    in.distMeters = 40.0f;
    in.availPhysMB = 8192u;
    CHECK(EvaluateShipApproachPreMount(in).eligible);

    // At the Key a scene waits for the player in the hall. The Eye's hall has none.
    in.destCellFormId = 0x00234E05u;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kSceneWaitsInside);
    in.destCellFormId = 0x0001285Bu;
    CHECK(EvaluateShipApproachPreMount(in).eligible);

    // Any other docked ship stays unloaded, whatever the distance. Going back to the home ship does not depend on it.
    in.destIsStarstation = false;
    in.distMeters = 1.0f;
    CHECK(EvaluateShipApproachPreMount(in).reason == ShipApproachRejectReason::kNotStarstation);
    in.kind = ShipApproachPreMountKind::kDockedReturnHome;
    in.distMeters = 18.0f;
    CHECK(EvaluateShipApproachPreMount(in).eligible);
    in.distMeters = 18.01f;
    CHECK(!EvaluateShipApproachPreMount(in).eligible);
    CHECK(!ShouldCancelShipApproachPreMount(in.kind, true, true, false, false, 28.0f));
    CHECK(ShouldCancelShipApproachPreMount(in.kind, true, true, false, false, 28.01f));

    // Moving far away cancels even during the brief return window.
    CHECK(!ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedVerticalBay, true, true, false, false, 30.0f));
    CHECK(ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedVerticalBay, true, true, false, false, 35.0f));
    CHECK(!ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedHorizontalBay, true, true, false, false, 30.0f));
    CHECK(ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedHorizontalBay, true, true, false, false, 35.0f));

    // Close by, it still ends when the feature is off, the ship has changed, a menu opens or a space battle starts
    const auto kind = ShipApproachPreMountKind::kLandedVerticalBay;
    CHECK(ShouldCancelShipApproachPreMount(kind, false, true, false, false, 5.0f));
    CHECK(ShouldCancelShipApproachPreMount(kind, true, false, false, false, 5.0f));
    CHECK(ShouldCancelShipApproachPreMount(kind, true, true, true, false, 5.0f));
    CHECK(ShouldCancelShipApproachPreMount(kind, true, true, false, true, 5.0f));
}

void TestLandedBoardingIntent()
{
    using Entrance = LandedApproach::Entrance;
    constexpr Entrance taiyo{ kSourceShip, 1, 0x001721E1u, {}, 0.0f };
    constexpr Entrance stroud{ kSourceShip, 2, 0x0016C025u, {}, 0.0f };
    constexpr Entrance hatch{ kSourceShip, 3, 0x00144F86u, {}, 0.0f };
    const auto onCourse = [](const Entrance& door, Vec3 start, Vec3 step) {
        LandedApproach path;
        CHECK(!path.WantsInterior(door, start, 0, false, false));
        const Vec3 next{ start.x + step.x, start.y + step.y, start.z + step.z };
        CHECK(!path.WantsInterior(door, next, 100, false, false));
        return path.WantsInterior(door, { next.x + step.x, next.y + step.y, next.z + step.z }, 200, false, false);
    };
    constexpr Vec3 toward{ 0, -1, 0 };
    CHECK(onCourse(taiyo, { 0, 13, 0 }, toward));
    CHECK(onCourse(taiyo, { 1, 9, -3 }, { 0, -0.5f, 0.25f }));
    CHECK(onCourse(stroud, { 8, 0, 0 }, { -0.5f, 0, 0 }));
    CHECK(onCourse(hatch, { 0, -8, 0 }, { 0, 0.5f, 0 }));
    CHECK(!onCourse(taiyo, { 0, -8, 0 }, { 0, 0.5f, 0 }));  // behind the bay
    CHECK(!onCourse(taiyo, { 0, 8, 0 }, { 0, 0.5f, 0 }));
    CHECK(!onCourse(taiyo, { 0, 2, 0 }, {}));
    CHECK(!onCourse(taiyo, { 0, 2, 0 }, { 0, -0.01f, 0 }));
    CHECK(!onCourse(taiyo, { -2, 0.5f, 0 }, { 1, 0, 0 }));  // running across the opening
    CHECK(!onCourse(taiyo, { 3, 10, 0 }, toward));          // misses by three metres
    CHECK(!onCourse(taiyo, { 0, 8, 3 }, toward));           // on the roof
    CHECK(!onCourse(taiyo, { 0, 9, 0 }, { 0, -3, 0 }));     // position jump
    CHECK(!onCourse(taiyo, { 0, 15, 0 }, toward));

    LandedApproach path;
    CHECK(!path.WantsInterior(taiyo, { 0, 9, 0 }, 0, false, false));
    CHECK(!path.WantsInterior(taiyo, { 0, 8, 0 }, 100, false, false));
    CHECK(!path.WantsInterior(taiyo, { 0, 7, 0 }, 600, false, false));  // stale sample
    CHECK(!path.WantsInterior(taiyo, { 0, 6, 0 }, 700, false, false));
    CHECK(!path.WantsInterior(hatch, { 0, 5, 0 }, 800, false, false));  // different entrance
    CHECK(!path.WantsInterior(hatch, { 0, 4, 0 }, 900, false, false));
    CHECK(!path.WantsInterior(hatch, { 0, 3, 0 }, 1000, false, true));  // combat or blocked
    CHECK(!path.WantsInterior(hatch, { 0, 2, 0 }, 1100, false, false));
    CHECK(path.WantsInterior(hatch, { 0, 1, 0 }, 1200, false, false));
    CHECK(!path.WantsInterior(hatch, {}, 1300, false, true));
    CHECK(path.WantsInterior(hatch, {}, 1400, false, false));  // at the hatch

    // After the doors close, a quick return keeps the existing scene. Loitering cannot reload it.
    LandedApproach leaving;
    CHECK(leaving.WantsInterior(taiyo, { 0, 8, 0 }, 1000, true, false));
    CHECK(leaving.WantsInterior(taiyo, { 0, 8, 0 }, 3400, true, false));
    CHECK(leaving.WantsInterior(taiyo, { 0, 7, 0 }, 3500, true, false));
    CHECK(leaving.WantsInterior(taiyo, { 0, 6, 0 }, 3600, true, false));
    CHECK(leaving.WantsInterior(taiyo, { 0, 7, 0 }, 6099, true, false));
    CHECK(!leaving.WantsInterior(taiyo, { 0, 7, 0 }, 6100, true, false));
    CHECK(!leaving.WantsInterior(taiyo, { 0, 7, 0 }, 6200, false, false));
    CHECK(!leaving.WantsInterior(taiyo, { 0, 6, 0 }, 6300, false, false));
    CHECK(leaving.WantsInterior(taiyo, { 0, 5, 0 }, 6400, false, false));
    CHECK(leaving.WantsInterior(taiyo, { 0, 5, 0 }, 8800, true, false));
    CHECK(leaving.WantsInterior(taiyo, { 0, 4, 0 }, 8900, true, false));
    CHECK(!leaving.WantsInterior(taiyo, { 0, 5, 0 }, 9000, true, false));  // a single step back
}

void TestLandedApproachKinds()
{
    using enum ShipApproachPreMountKind;

    CHECK(LandedApproachKindOf(0x001721E1u) == kLandedHorizontalBay);  // Taiyo Ship Bed 200
    CHECK(LandedApproachKindOf(0x000F009Eu) == kLandedHorizontalBay);
    CHECK(LandedApproachKindOf(0x0021A34Fu) == kLandedHorizontalBay);  // openable bulkhead
    CHECK(LandedApproachKindOf(0x00144F86u) == kLandedVerticalBay);    // ladder hatch
    CHECK(LandedApproachKindOf(0x00010825u) == kLandedVerticalBay);    // Starborn ship
    CHECK(LandedApproachKindOf(0x00169FABu) == kNone);                 // docking door

    // Doors from a full, a medium and a small plugin load ahead like a hatch, but never become a walk-in bay
    for (const std::uint32_t modded : { 0x07001234u, 0xFD010800u, 0xFE001800u }) {
        CHECK(LandedApproachKindOf(modded) == kLandedVerticalBay);
        CHECK(!IsOpenableHorizontalShipDoor(modded));
        CHECK(GetShipDoorArchetypeGeometry(modded).thinAxis == DoorThinAxis::kNone);
    }

    // They follow the switches for landed ships, walk-in bays and docked ships
    const ShipTransitionConfig cfg{};
    CHECK(!IsApproachEnabled(kNone, cfg));
    for (const auto kind : { kLandedVerticalBay, kLandedHorizontalBay, kDockedBoardPartner, kDockedReturnHome }) {
        CHECK(IsApproachEnabled(kind, cfg));
    }
    auto noWalkIn = cfg;
    noWalkIn.horizontalBayWalkThrough = false;
    CHECK(IsApproachEnabled(kLandedVerticalBay, noWalkIn));
    CHECK(!IsApproachEnabled(kLandedHorizontalBay, noWalkIn));
    auto noLanded = cfg;
    noLanded.landedEnabled = false;
    CHECK(!IsApproachEnabled(kLandedVerticalBay, noLanded));
    CHECK(!IsApproachEnabled(kLandedHorizontalBay, noLanded));
    CHECK(IsApproachEnabled(kDockedReturnHome, noLanded));
    auto noDocked = cfg;
    noDocked.dockedEnabled = false;
    CHECK(!IsApproachEnabled(kDockedBoardPartner, noDocked));
    CHECK(!IsApproachEnabled(kDockedReturnHome, noDocked));
}

void TestPerformanceMode()
{
    using enum ShipApproachPreMountKind;
    constexpr std::array kKinds{ kLandedVerticalBay, kLandedHorizontalBay, kDockedBoardPartner, kDockedReturnHome };

    const ShipTransitionConfig usual{};
    CHECK(!usual.performanceMode);
    for (const auto kind : kKinds) {
        CHECK(LoadsShipAhead(kind, usual));
    }

    // A landed ship does not load ahead, and one that its door has just been shut on goes, however close the player is. The
    // door still counts as one that the ship stays behind while it swings. Docked ships do not change.
    ShipTransitionConfig cfg{};
    cfg.performanceMode = true;
    for (const auto kind : kKinds) {
        CHECK(LoadsShipAhead(kind, cfg) == !IsLandedApproach(kind));
        CHECK(IsApproachEnabled(kind, cfg));
        CHECK(ShouldCancelShipApproachPreMount(kind, LoadsShipAhead(kind, cfg), true, false, false, 1.0f) == IsLandedApproach(kind));
    }
    CHECK(!LoadsShipAhead(kNone, cfg));
    cfg.dockedEnabled = false;
    CHECK(!LoadsShipAhead(kDockedBoardPartner, cfg));
}

void TestDelayedBoarding()
{
    using enum DelayedBoarding::Action;
    constexpr DelayedBoarding::Input kLoading{ .isPlayerThere = true, .dtMs = 100.0 };
    constexpr DelayedBoarding::Input kLoaded{ .isShipLoaded = true, .isPlayerThere = true, .dtMs = 100.0 };

    // The door opens in the frame in which the ship is there
    {
        ShipLoadWait wait;
        CHECK(!wait.IsOver(false, 16.0));
        CHECK(!wait.IsOver(false, 500.0));
        CHECK(wait.IsOver(true, 16.0));
        CHECK(ShipLoadWait{}.IsOver(true, 0.0));
    }

    // A very large ship on a slow PC gets the time it needs, and one that does not load keeps nobody out
    {
        ShipLoadWait wait;
        double       waitedMs = 0.0;
        while (!wait.IsOver(false, 100.0) && waitedMs < 60000.0) {
            waitedMs += 100.0;
        }
        CHECK(waitedMs >= 12000.0 && waitedMs <= 15000.0);
    }

    // The press counts once, when the ship is there, and the ship then belongs to the open door
    {
        DelayedBoarding boarding;
        for (int i = 0; i < 5; ++i) {
            CHECK(boarding.IsWaiting());
            CHECK(boarding.Update(kLoading) == kNone);
        }
        CHECK(boarding.Update(kLoaded) == kUseDoor);
        CHECK(!boarding.IsWaiting());
        auto open = kLoaded;
        open.isBayOpen = true;
        CHECK(boarding.Update(open) == kLeaveShip);
    }

    // A door that nobody can walk through opens first and then the game moves the player. If it never does, the ship goes.
    {
        DelayedBoarding boarding;
        CHECK(boarding.Update(kLoaded) == kUseDoor);
        for (int i = 0; i < 40; ++i) {
            CHECK(boarding.Update(kLoaded) == kNone);
        }
        auto action = kNone;
        for (int i = 0; i < 20 && action == kNone; ++i) {
            action = boarding.Update(kLoaded);
        }
        CHECK(action == kUnloadShip);
    }

    // Whoever walks away does not find the door open later, not even if the ship is there just then
    {
        DelayedBoarding boarding;
        CHECK(boarding.Update(kLoading) == kNone);
        auto gone = kLoaded;
        gone.isPlayerThere = false;
        CHECK(boarding.Update(gone) == kUnloadShip);
    }

    // A ship that does not load keeps nobody out, and the door is still used only once
    {
        DelayedBoarding boarding;
        int             uses = 0;
        for (int i = 0; i < 300; ++i) {
            uses += boarding.Update(kLoading) == kUseDoor;
        }
        CHECK(uses == 1);
    }
}

void TestAutosaveNpcAndVisualSnapPolicies()
{
    // Deferred travel autosave
    DeferredTravelAutosaveState save{};
    CHECK(!save.IsFlushDue(20000, false, false, false, false));
    save.Arm(100);
    CHECK(!save.IsFlushDue(200, false, false, false, false));
    CHECK(!save.IsFlushDue(799, false, false, false, false));
    CHECK(!save.IsFlushDue(800, true, false, false, false));
    CHECK(!save.IsFlushDue(900, false, false, false, false));
    CHECK(!save.IsFlushDue(1500, false, false, true, false));
    CHECK(!save.IsFlushDue(1501, false, false, false, true));
    CHECK(save.IsFlushDue(1502, false, false, false, false));
    // The game would drop an autosave during a conversation, so it stays due until saving is allowed
    CHECK(!save.TryBeginFlush(false));
    CHECK(save.pending && !save.flushingNow);
    CHECK(save.IsFlushDue(60000, false, false, false, false));
    CHECK(save.TryBeginFlush(true));
    CHECK(!save.pending && save.flushingNow);
    CHECK(!save.IsFlushDue(60001, false, false, false, false));
    CHECK(!save.TryBeginFlush(true));
    save.Arm(2000);
    CHECK(save.pending && !save.flushingNow && save.doorwayClearSinceMs == 0);
    CHECK(!save.IsFlushDue(16999, true, false, false, false));
    CHECK(!save.IsFlushDue(17000, true, true, false, false));
    CHECK(save.IsFlushDue(17001, true, false, false, false));
    save = {};  // reset while the game was asked whether it allows saving
    CHECK(!save.TryBeginFlush(true));

    CHECK(EvaluateDeferredTravelAutosave(true, false, 0.0, 2000.0, false, false) == DeferredTravelAutosaveAction::kWait);
    CHECK(EvaluateDeferredTravelAutosave(false, false, 300.0, 2000.0, false, false) == DeferredTravelAutosaveAction::kWait);
    CHECK(EvaluateDeferredTravelAutosave(false, false, 700.0, 2000.0, false, false) == DeferredTravelAutosaveAction::kFlushNow);
    CHECK(EvaluateDeferredTravelAutosave(true, false, 0.0, 16000.0, false, false) == DeferredTravelAutosaveAction::kFlushNow);
    CHECK(EvaluateDeferredTravelAutosave(true, true, 0.0, 16000.0, false, false) == DeferredTravelAutosaveAction::kWait);
    CHECK(EvaluateDeferredTravelAutosave(false, false, 1000.0, 20000.0, true, false) == DeferredTravelAutosaveAction::kWait);

    // A move the game was asked for but has not made
    CHECK(!IsMoveRequestStale(500.0));
    CHECK(!IsMoveRequestStale(kMaxMoveRequestAgeMs));
    CHECK(IsMoveRequestStale(kMaxMoveRequestAgeMs + 1.0));

    // Leaving a ship while the world outside is still loading
    CHECK(EvaluateExitWait(true, true, 0.0) == ExitWaitAction::kArrive);
    CHECK(EvaluateExitWait(true, true, 250.0) == ExitWaitAction::kArrive);
    CHECK(EvaluateExitWait(false, true, 0.0) == ExitWaitAction::kWait);
    CHECK(EvaluateExitWait(true, false, 249.0) == ExitWaitAction::kWait);
    CHECK(EvaluateExitWait(false, true, 250.0) == ExitWaitAction::kUseGameWait);
    CHECK(EvaluateExitWait(true, false, 250.0) == ExitWaitAction::kUseGameWait);

    // Others at a bay that is held open: ahead of the player, or behind them
    constexpr OpenBayDoors ahead{ 0x100u, 0x200u, OpenBayDoors::Phase::kBeforeCrossing };
    constexpr OpenBayDoors behind{ 0x300u, 0x400u, OpenBayDoors::Phase::kAfterCrossing };
    CHECK(ahead.HeldForOthers(0x100u) && ahead.HeldForOthers(0x200u) && !ahead.HeldForOthers(0x300u));
    CHECK(behind.HeldForOthers(0x300u) && behind.HeldForOthers(0x400u) && !behind.HeldForOthers(0x100u));
    CHECK(!ahead.Contains(0u) && !OpenBayDoors{}.Contains(0u));

    for (const auto doorId : { 0x100u, 0x200u }) {
        CHECK(CanOthersPassOpenBay(ahead, doorId, /*isActor=*/true, /*isCompanion=*/false));
        CHECK(!CanOthersPassOpenBay(ahead, doorId, /*isActor=*/true, /*isCompanion=*/true));
        CHECK(!CanOthersPassOpenBay(ahead, doorId, /*isActor=*/false, /*isCompanion=*/false));
    }
    CHECK(CanOthersPassOpenBay(behind, 0x300u, /*isActor=*/true, /*isCompanion=*/false));
    CHECK(!CanOthersPassOpenBay(behind, 0x300u, /*isActor=*/true, /*isCompanion=*/true));
    CHECK(CanOthersPassOpenBay(behind, 0x400u, /*isActor=*/true, /*isCompanion=*/true));

    // Who the game would have taken along when the player walked through, and who of them has still not come moments later
    constexpr FollowerPlace across{ .isAcross = true, .metersFromPlayer = 2.0f };
    constexpr FollowerPlace beside{ .isAcross = false, .metersFromPlayer = 2.0f };
    constexpr FollowerPlace farOff{ .isAcross = false, .metersFromPlayer = 300.0f };
    CHECK(IsLeftBehind(across) && IsLeftBehind(farOff) && !IsLeftBehind(beside));
    CHECK(HasStillToCome(across, across) && HasStillToCome(farOff, farOff));
    CHECK(!HasStillToCome(across, beside) && !HasStillToCome(farOff, beside));
    // A quest has put them where it needs them, which may be a long way from the player
    CHECK(!HasStillToCome(across, farOff));

    // VisualSnapTracker countdown & back-to-back arm safety
    VisualSnapTracker tracker{};
    tracker.Arm(true);
    tracker.preExposureOverridden = true;
    tracker.shadowGiOverridden = true;

    // A second arm while active must keep these set, or the overrides would be captured as the game's own values
    tracker.Arm(true);
    CHECK(tracker.preExposureOverridden && tracker.shadowGiOverridden);

    const auto tick1 = tracker.TickFrame();
    CHECK(tick1.restorePreExposure);
    CHECK(tick1.reArmInitHistory);
    CHECK(!tick1.restoreShadowGi);
    CHECK(tracker.active);

    const auto tick2 = tracker.TickFrame();
    CHECK(!tick2.restorePreExposure);
    CHECK(tick2.restoreShadowGi);
    CHECK(!tracker.active);

    // Walking through a doorway leaves the exposure alone and only has shadows and indirect light settle
    tracker.Arm(false);
    tracker.shadowGiOverridden = true;
    const auto walk1 = tracker.TickFrame();
    CHECK(!walk1.reArmInitHistory && !walk1.restorePreExposure && tracker.active);
    const auto walk2 = tracker.TickFrame();
    CHECK(walk2.restoreShadowGi && !tracker.active);

    // Walking right after a cut must still give the pre-exposure setting back
    tracker.Arm(true);
    tracker.preExposureOverridden = true;
    tracker.Arm(false);
    CHECK(tracker.TickFrame().restorePreExposure);
    (void)tracker.TickFrame();
    CHECK(!tracker.active);

    // ForceRestore
    tracker.Arm(true);
    tracker.preExposureOverridden = true;
    tracker.shadowGiOverridden = true;
    const auto forced = tracker.ForceRestore();
    CHECK(forced.restorePreExposure && forced.restoreShadowGi);
    CHECK(!tracker.active);
}

void TestLightingBlend()
{
    // The first picture still has the old lighting, and there is no jump at either end
    CHECK(LightingBlendShare(0.0f) == 0.0f);
    CHECK(LightingBlendShare(0.016f) < 0.01f);
    CHECK(Near(LightingBlendShare(0.3f), 0.5f));
    CHECK(LightingBlendShare(0.584f) > 0.99f);
    CHECK(LightingBlendShare(0.6f) == 1.0f && LightingBlendShare(30.0f) == 1.0f);

    const std::array<int, 6> tables{};
    const auto               table = [&](std::size_t i) -> const void* { return &tables[i]; };
    const auto               weightOf = [](const ColorGrade& grade, const void* wanted) {
        float weight = 0.0f;
        for (std::size_t i = 0u; i < grade.tables.size(); ++i) {
            weight += grade.tables[i] == wanted ? grade.weights[i] : 0.0f;
        }
        return weight;
    };
    const auto allLoaded = [](const ColorGrade& grade) {
        return std::ranges::all_of(grade.tables, [](const void* entry) { return entry != nullptr; });
    };

    // A ship has one table of its own. Outside there are two, for the time of day. The last one is the game's spare.
    const ColorGrade ship{ { 1.0f, 0.0f, 0.0f, 0.0f }, { table(0), table(5), table(5), table(5) } };
    const ColorGrade outside{ { 0.25f, 0.75f, 0.0f, 0.0f }, { table(1), table(2), table(5), table(5) } };
    const auto       start = MixColorGrades(ship, outside, 0.0f);
    CHECK(Near(weightOf(start, table(0)), 1.0f) && allLoaded(start));
    const auto middle = MixColorGrades(ship, outside, 0.5f);
    CHECK(Near(weightOf(middle, table(0)), 0.5f) && Near(weightOf(middle, table(1)), 0.125f) &&
          Near(weightOf(middle, table(2)), 0.375f) && allLoaded(middle));

    // The same table on both sides stays one table
    const auto same = MixColorGrades(ship, ship, 0.3f);
    CHECK(Near(weightOf(same, table(0)), 1.0f));
    CHECK(std::ranges::count_if(same.weights, [](float weight) { return weight > 0.0f; }) == 1);

    // Five tables do not fit: the weakest goes, and the total stays what it was
    const ColorGrade changingWeather{ { 0.1f, 0.3f, 0.2f, 0.4f }, { table(1), table(2), table(3), table(4) } };
    const auto       crowded = MixColorGrades(ship, changingWeather, 0.5f);
    CHECK(weightOf(crowded, table(1)) == 0.0f && weightOf(crowded, table(0)) > 0.5f && allLoaded(crowded));
    CHECK(Near(crowded.weights[0] + crowded.weights[1] + crowded.weights[2] + crowded.weights[3], 1.0f));

    // Without any color grading there is nothing to mix
    const ColorGrade none{ {}, { table(5), table(5), table(5), table(5) } };
    CHECK(MixColorGrades(none, none, 0.5f).tables == none.tables);
}

void TestDockedAirlockPolicyAndRefDeferral()
{
    // Opt-in gate requires plugin enabled, docked transitions enabled, and dockedAirlock enabled.
    ShipTransitionConfig cfg{};
    CHECK(!cfg.dockedAirlock);
    CHECK(!IsDockedAirlockEnabled(true, cfg));

    cfg.dockedAirlock = true;
    CHECK(IsDockedAirlockEnabled(true, cfg));
    CHECK(!IsDockedAirlockEnabled(false, cfg));

    cfg.dockedEnabled = false;
    CHECK(!IsDockedAirlockEnabled(true, cfg));

    using TransitionCellRefDeferral::DeferralQueue;
    using TransitionCellRefDeferral::EnqueueResult;

    struct Item
    {
        std::uint32_t id{ 0u };
        int           seq{ 0 };
    };
    const auto keyOf = [](const Item& item) noexcept { return item.id; };

    DeferralQueue<Item> queue;
    CHECK(!queue.IsActive());
    CHECK(queue.TryEnqueue({ 0x5986u, 1 }, keyOf) == EnqueueResult::kNotActive);

    // Inactive scope leaves queue disarmed so callers run inline.
    std::vector<int> drained;
    queue.RunScoped(
        false,
        [&]() {
            CHECK(!queue.IsActive());
            CHECK(queue.TryEnqueue({ 0x5986u, 1 }, keyOf) == EnqueueResult::kNotActive);
        },
        [&](const Item& item) {
            drained.push_back(item.seq);
            return true;
        });
    CHECK(drained.empty());

    // Active scope defers unique items, deduplicates repeats, and drains FIFO only after scan finishes.
    bool scanFinished = false;
    queue.RunScoped(
        true,
        [&]() {
            CHECK(queue.IsActive());
            CHECK(queue.TryEnqueue({ 0x5986u, 1 }, keyOf) == EnqueueResult::kEnqueued);
            CHECK(queue.TryEnqueue({ 0x5986u, 2 }, keyOf) == EnqueueResult::kDuplicate);
            CHECK(queue.TryEnqueue({ 0x9999u, 3 }, keyOf) == EnqueueResult::kEnqueued);
            // Nested scan inside an active read lock must not drain prematurely.
            queue.RunScoped(
                true,
                [&]() {
                    CHECK(queue.IsActive());
                    CHECK(queue.TryEnqueue({ 0xAAAAu, 4 }, keyOf) == EnqueueResult::kEnqueued);
                },
                [&](const Item& item) {
                    drained.push_back(-item.seq);
                    return true;
                });
            CHECK(drained.empty());
            scanFinished = true;
        },
        [&](const Item& item) {
            CHECK(scanFinished);
            CHECK(!queue.IsActive());
            drained.push_back(item.seq);
            return true;
        });
    CHECK(!queue.IsActive());
    CHECK((drained == std::vector<int>{ 1, 3, 4 }));

    // Draining stops immediately if callback returns false (e.g. world teardown).
    drained.clear();
    queue.RunScoped(
        true,
        [&]() {
            CHECK(queue.TryEnqueue({ 1u, 10 }, keyOf) == EnqueueResult::kEnqueued);
            CHECK(queue.TryEnqueue({ 2u, 20 }, keyOf) == EnqueueResult::kEnqueued);
            CHECK(queue.TryEnqueue({ 3u, 30 }, keyOf) == EnqueueResult::kEnqueued);
        },
        [&](const Item& item) {
            drained.push_back(item.seq);
            return item.seq < 20;
        });
    CHECK((drained == std::vector<int>{ 10, 20 }));

    // A nested RunScoped invoked during drain gets its own independent batch.
    drained.clear();
    queue.RunScoped(
        true,
        [&]() { CHECK(queue.TryEnqueue({ 1u, 100 }, keyOf) == EnqueueResult::kEnqueued); },
        [&](const Item& item) {
            drained.push_back(item.seq);
            queue.RunScoped(
                true,
                [&]() { CHECK(queue.TryEnqueue({ 2u, 200 }, keyOf) == EnqueueResult::kEnqueued); },
                [&](const Item& inner) {
                    drained.push_back(inner.seq);
                    return true;
                });
            return true;
        });
    CHECK((drained == std::vector<int>{ 100, 200 }));

    // Exception during scan resets queue state cleanly without draining partial moves.
    drained.clear();
    bool       caught = false;
    const auto failOnTwo = [](int value) {
        if (value == 2) {
            throw std::runtime_error("scan failure");
        }
    };
    try {
        int seen = 0;
        queue.RunScoped(
            true,
            [&]() {
                CHECK(queue.TryEnqueue({ 1u, 99 }, keyOf) == EnqueueResult::kEnqueued);
                seen += 2;
                failOnTwo(seen);
            },
            [&](const Item& item) {
                drained.push_back(item.seq);
                return true;
            });
    } catch (const std::runtime_error&) {
        caught = true;
    }
    CHECK(caught);
    CHECK(!queue.IsActive());
    CHECK(drained.empty());
    CHECK(queue.TryEnqueue({ 1u, 99 }, keyOf) == EnqueueResult::kNotActive);
}
