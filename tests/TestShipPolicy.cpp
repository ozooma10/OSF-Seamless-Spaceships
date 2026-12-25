#include "ShipPolicy.h"
#include "TestHarness.h"

#include <algorithm>
#include <utility>

using namespace OSF::Seamless;
using OSF::Seamless::Tests::Near;

namespace
{
    LandedShipProbe MakeValidLandedProbe(ShipTransitionDirection dir)
    {
        LandedShipProbe p{};
        p.direction = dir;
        p.coreHooksHealthy = true;
        p.shipHelpersVerified = true;
        p.exitForceLoadHooked = true;
        p.shipRefValid = true;
        p.shipHas3D = true;
        p.shipIsPlayerHomeShip = true;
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

    DockedShipProbe MakeValidDockedProbe(ShipTransitionDirection dir)
    {
        DockedShipProbe p{};
        p.direction = dir;
        p.coreHooksHealthy = true;
        p.shipHelpersVerified = true;
        p.cockpitBoardHooked = true;
        p.dockedCockpitBoardHooked = true;
        p.homeShipValid = true;
        p.homeShipHas3D = true;
        p.homeShipInSpace = true;
        p.homeShipDocked = true;
        p.partnerShipValid = true;
        p.dockedPartnerMatches = true;
        p.sourceCellValid = true;
        p.destCellValid = true;
        p.sourceCellAllowedKind = true;
        p.destCellAllowedKind = true;

        const bool isBoard =
            (dir == ShipTransitionDirection::kDockedBoardDoor ||
             dir == ShipTransitionDirection::kDockedBoardCockpit);
        p.sourceIsHomeShip = isBoard;
        p.destIsHomeShip = !isBoard;
        p.hasTargetFurnHandle = (dir == ShipTransitionDirection::kDockedReturnCockpit);
        return p;
    }
}

void TestCellClassification()
{
    CHECK(ClassifyCellFlagsAndSubtype(0x0000u, false, 0u) == InteriorCellKind::kNotInterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, false, 0u) == InteriorCellKind::kStandardInterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, true, 4u) == InteriorCellKind::kStandardInterior);
    CHECK(ClassifyCellFlagsAndSubtype(0x0001u, true, 5u) == InteriorCellKind::kSpaceshipInterior);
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

    // Config toggles
    {
        auto disabledCfg = cfg;
        disabledCfg.landedEnabled = false;
        CHECK(EvaluateLandedShipEligibility(MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor), disabledCfg).reason == ShipRejectReason::kDisabled);

        disabledCfg = cfg;
        disabledCfg.landedCockpitBoard = false;
        CHECK(EvaluateLandedShipEligibility(MakeValidLandedProbe(ShipTransitionDirection::kBoardCockpit), disabledCfg).reason == ShipRejectReason::kDisabled);

        disabledCfg = cfg;
        disabledCfg.landedCockpitExit = false;
        CHECK(EvaluateLandedShipEligibility(MakeValidLandedProbe(ShipTransitionDirection::kExitCockpit), disabledCfg).reason == ShipRejectReason::kDisabled);
    }

    // Exit requires ForceLoadingScreen hook; boarding does not
    {
        auto pExit = MakeValidLandedProbe(ShipTransitionDirection::kExitDoor);
        pExit.exitForceLoadHooked = false;
        CHECK(EvaluateLandedShipEligibility(pExit, cfg).reason == ShipRejectReason::kHooksUnhealthy);

        auto pBoard = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        pBoard.exitForceLoadHooked = false;
        CHECK(EvaluateLandedShipEligibility(pBoard, cfg).eligible);
    }

    // Blocking UI, combat, locks, homeShipOnly, space/docked/landed, worldspace/grid checks
    {
        auto p = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        p.spaceshipEditorOpen = true;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kBlockingUiOpen);

        p = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        p.playerInCombat = true;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kPlayerBusyOrSpaceCombat);

        p = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        p.doorLocked = true;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kDoorLockedOrFlagged);

        p = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        p.shipIsPlayerHomeShip = false;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kNotOwnedHomeShip);
        auto nonHomeCfg = cfg;
        nonHomeCfg.homeShipOnly = false;
        CHECK(EvaluateLandedShipEligibility(p, nonHomeCfg).eligible);

        p = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        p.shipInSpace = true;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kShipInSpace);

        p = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        p.shipDocked = true;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kShipDocked);

        p = MakeValidLandedProbe(ShipTransitionDirection::kBoardDoor);
        p.shipIsLanded = false;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kShipNotLanded);

        p = MakeValidLandedProbe(ShipTransitionDirection::kExitDoor);
        p.tesWorldSpaceFormId = 0x00099999u;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kExteriorNotAlive);

        p = MakeValidLandedProbe(ShipTransitionDirection::kExitDoor);
        p.destGridCellAttached = false;
        CHECK(EvaluateLandedShipEligibility(p, cfg).reason == ShipRejectReason::kDestGridNotAttached);
    }
}

void TestDockedShipEligibility()
{
    ShipTransitionConfig cfg{};

    for (auto dir : { ShipTransitionDirection::kDockedBoardDoor, ShipTransitionDirection::kDockedBoardCockpit,
                      ShipTransitionDirection::kDockedReturnDoor, ShipTransitionDirection::kDockedReturnCockpit }) {
        const auto res = EvaluateDockedShipEligibility(MakeValidDockedProbe(dir), cfg);
        CHECK(res.eligible);
        CHECK(res.reason == ShipRejectReason::kEligible);
    }

    // Space combat, undocked, landed, partner mismatch, missing hooks
    {
        auto p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.playerInSpaceCombat = true;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kPlayerBusyOrSpaceCombat);

        p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.homeShipDocked = false;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kShipNotDocked);

        p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.homeShipLanded = true;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kShipLanded);

        p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardDoor);
        p.dockedPartnerMatches = false;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kDockedPartnerMismatch);

        p = MakeValidDockedProbe(ShipTransitionDirection::kDockedBoardCockpit);
        p.dockedCockpitBoardHooked = false;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kHooksUnhealthy);

        p = MakeValidDockedProbe(ShipTransitionDirection::kDockedReturnCockpit);
        p.hasTargetFurnHandle = false;
        CHECK(EvaluateDockedShipEligibility(p, cfg).reason == ShipRejectReason::kInvalidCellKind);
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

    // Stroud uncut outer hull shell identification
    CHECK(IsStroudBayUncutHullShellBase(0x001A1D8Eu));
    CHECK(IsStroudBayUncutHullShellBase(0x001A1D8Fu));
    CHECK(!IsStroudBayUncutHullShellBase(0x001721E1u));

    // Horizontal landing bay walk-through eligibility
    ShipTransitionConfig            cfg{};
    ShipWalkThroughEligibilityInput in{};
    in.direction = ShipTransitionDirection::kBoardDoor;
    in.pluginEnabled = true;
    in.baseShipEligible = true;
    in.subSceneHelpersVerified = true;
    in.shipSubSceneAlreadyMounted = false;
    in.doorABaseFormId = 0x001721E1u;
    in.doorBBaseFormId = 0x001FCA00u;
    in.availPhysMB = 8192u;

    auto res = EvaluateShipWalkThroughEligibility(in, cfg);
    CHECK(res.eligible);

    // Low RAM blocks cold pre-mount, but already-mounted succeeds
    in.availPhysMB = 512u;
    res = EvaluateShipWalkThroughEligibility(in, cfg);
    CHECK(!res.eligible);
    CHECK(res.reason == ShipWalkThroughRejectReason::kLowMemoryForShipPreMount);

    in.shipSubSceneAlreadyMounted = true;
    res = EvaluateShipWalkThroughEligibility(in, cfg);
    CHECK(res.eligible);

    // Ladder hatches, docking plugs, Starborn doors and docked airlocks stay instant
    in.doorABaseFormId = 0x00144F85u;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kVerticalLadderHatch);
    in.doorABaseFormId = 0x00169FABu;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kStaticPlugDockingDoor);
    in.doorABaseFormId = 0x00010825u;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kStarbornSpecialDoor);
    in.doorABaseFormId = 0x001721E1u;
    in.direction = ShipTransitionDirection::kDockedBoardDoor;
    CHECK(!EvaluateShipWalkThroughEligibility(in, cfg).eligible);

    // A ladder bay stays instant in both directions
    in.direction = ShipTransitionDirection::kBoardDoor;
    in.doorABaseFormId = 0x00144F86u;
    in.doorBBaseFormId = 0x00144F85u;
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kVerticalLadderHatch);
    in.direction = ShipTransitionDirection::kExitDoor;
    std::swap(in.doorABaseFormId, in.doorBBaseFormId);
    CHECK(EvaluateShipWalkThroughEligibility(in, cfg).reason == ShipWalkThroughRejectReason::kVerticalLadderHatch);

    // Deferred exit detach policy
    CHECK(ShouldDeferShipDetachOnExitReturn(cfg, true, true, true, 0x1234u));
    CHECK(!ShouldDeferShipDetachOnExitReturn(cfg, true, false, true, 0x1234u));
    CHECK(!ShouldDeferShipDetachOnExitReturn(cfg, true, true, false, 0x1234u));
    CHECK(!ShouldDeferShipDetachOnExitReturn(cfg, true, true, true, 0u));
    auto noReturnView = cfg;
    noReturnView.horizontalBayReturnView = false;
    CHECK(!ShouldDeferShipDetachOnExitReturn(noReturnView, true, true, true, 0x1234u));
}

void TestApproachPreMountAndHysteresis()
{
    ShipTransitionConfig      cfg{};
    ShipApproachPreMountInput in{};
    in.kind = ShipApproachPreMountKind::kLandedVerticalBay;
    in.pluginEnabled = true;
    in.coreHooksHealthy = true;
    in.shipHelpersVerified = true;
    in.subSceneHelpersVerified = true;
    in.saveInternalHooked = true;
    in.shipStateValid = true;
    in.doorBaseFormId = 0x00144F85u;  // Nova/Deimos/Hope vertical hatch
    in.destIsSpaceshipInterior = true;
    in.distMeters = 14.0f;
    in.availPhysMB = 8192u;

    CHECK(EvaluateShipApproachPreMount(in, cfg).eligible);

    // Horizontal bay door is rejected for vertical approach pre-mount
    in.doorBaseFormId = 0x001721E1u;
    CHECK(EvaluateShipApproachPreMount(in, cfg).reason == ShipApproachRejectReason::kNotVerticalHatch);

    // Horizontal bay approach pre-mount accepts openable horizontal bay doors and rejects vertical hatches
    in.kind = ShipApproachPreMountKind::kLandedHorizontalBay;
    CHECK(EvaluateShipApproachPreMount(in, cfg).eligible);
    in.doorBaseFormId = 0x00144F85u;
    CHECK(EvaluateShipApproachPreMount(in, cfg).reason == ShipApproachRejectReason::kUnsupportedBayDoor);
    in.doorBaseFormId = 0x001721E1u;
    {
        auto noHorizPre = cfg;
        noHorizPre.horizontalBayApproachPreMount = false;
        CHECK(EvaluateShipApproachPreMount(in, noHorizPre).reason == ShipApproachRejectReason::kDisabledByConfig);
    }

    in.kind = ShipApproachPreMountKind::kLandedVerticalBay;
    in.doorBaseFormId = 0x00144F85u;

    // Out of radius & low RAM
    in.distMeters = 22.0f;
    CHECK(EvaluateShipApproachPreMount(in, cfg).reason == ShipApproachRejectReason::kOutOfTriggerRadius);
    in.distMeters = 10.0f;
    in.availPhysMB = cfg.preMountMinFreeMB;
    CHECK(EvaluateShipApproachPreMount(in, cfg).eligible);
    in.availPhysMB = cfg.preMountMinFreeMB - 1u;
    CHECK(EvaluateShipApproachPreMount(in, cfg).reason == ShipApproachRejectReason::kLowMemory);

    // A landed ship left mounted with no owner is taken over in range, whatever memory is free. It costs none.
    CHECK(!EvaluateShipApproachPreMount(in, cfg).adopt);
    in.destAlreadyMounted = true;
    CHECK(EvaluateShipApproachPreMount(in, cfg).eligible);
    CHECK(EvaluateShipApproachPreMount(in, cfg).adopt);
    in.distMeters = 22.0f;
    CHECK(EvaluateShipApproachPreMount(in, cfg).reason == ShipApproachRejectReason::kOutOfTriggerRadius);
    // The engine mounts docked interiors itself, so those are never taken over
    in.kind = ShipApproachPreMountKind::kDockedBoardPartner;
    CHECK(EvaluateShipApproachPreMount(in, cfg).reason == ShipApproachRejectReason::kAlreadyMounted);
    in.destAlreadyMounted = false;

    // Walking away waits for the interior to finish streaming in; anything more urgent does not
    CHECK(ShouldWaitForMountBeforeDetach(true, false, 1400.0));
    CHECK(!ShouldWaitForMountBeforeDetach(true, true, 1400.0));
    CHECK(!ShouldWaitForMountBeforeDetach(false, false, 1400.0));
    CHECK(!ShouldWaitForMountBeforeDetach(true, false, kMaxMountWaitMs));

    // Docked partner accepts 45 m trigger radius & any door base
    in.kind = ShipApproachPreMountKind::kDockedBoardPartner;
    in.doorBaseFormId = 0x00169FABu;
    in.distMeters = 40.0f;
    in.availPhysMB = 8192u;
    CHECK(EvaluateShipApproachPreMount(in, cfg).eligible);

    // Walk-away hysteresis: with keepBayOpenWhileNearShip=true (30 m + 4 m = 34 m), holds at 30 m and cancels at 35 m
    CHECK(!ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedVerticalBay, true, true, false, false, false, 30.0f, cfg));
    CHECK(ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedVerticalBay, true, true, false, false, false, 35.0f, cfg));
    CHECK(!ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedHorizontalBay, true, true, false, false, false, 30.0f, cfg));
    CHECK(ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedHorizontalBay, true, true, false, false, false, 35.0f, cfg));

    // With keepBayOpenWhileNearShip=false, falls back to approachCancelRadiusMeters (28 m)
    {
        auto noKeep = cfg;
        noKeep.keepBayOpenWhileNearShip = false;
        CHECK(!ShouldCancelShipApproachPreMount(
            ShipApproachPreMountKind::kLandedVerticalBay, true, true, false, false, false, 24.0f, noKeep));
        CHECK(ShouldCancelShipApproachPreMount(
            ShipApproachPreMountKind::kLandedVerticalBay, true, true, false, false, false, 30.0f, noKeep));
    }

    // Never cancel while player is inside managed cell
    CHECK(!ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind::kLandedVerticalBay, false, false, true, true, true, 999.0f, cfg));
}

void TestAutosaveNpcAndVisualSnapPolicies()
{
    // Deferred travel autosave
    CHECK(EvaluateDeferredTravelAutosave(true, true, 0.0, 2000.0, false, false) == DeferredTravelAutosaveAction::kWait);
    CHECK(EvaluateDeferredTravelAutosave(true, false, 300.0, 2000.0, false, false) == DeferredTravelAutosaveAction::kWait);
    CHECK(EvaluateDeferredTravelAutosave(true, false, 700.0, 2000.0, false, false) == DeferredTravelAutosaveAction::kFlushNow);
    CHECK(EvaluateDeferredTravelAutosave(true, true, 0.0, 16000.0, false, false) == DeferredTravelAutosaveAction::kFlushNow);
    CHECK(EvaluateDeferredTravelAutosave(true, false, 1000.0, 20000.0, true, false) == DeferredTravelAutosaveAction::kWait);
    CHECK(EvaluateDeferredTravelAutosave(false, true, 0.0, 0.0, false, false) == DeferredTravelAutosaveAction::kFlushNow);

    // NPC door activation suppression
    CHECK(ShouldSuppressNpcDoorActivate(0x100u, true, 0x100u, 0x200u, false, 0u));
    CHECK(ShouldSuppressNpcDoorActivate(0x200u, true, 0x100u, 0x200u, false, 0u));
    CHECK(ShouldSuppressNpcDoorActivate(0x300u, false, 0u, 0u, true, 0x300u));
    CHECK(!ShouldSuppressNpcDoorActivate(0x400u, true, 0x100u, 0x200u, true, 0x300u));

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
