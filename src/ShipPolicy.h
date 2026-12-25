#pragma once

#include "DoorwayMath.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace OSF::Seamless
{
    enum class InteriorCellKind : std::uint8_t
    {
        kUnknown = 0,
        kNotInterior,
        kStandardInterior,
        kSpaceshipInterior,
        kSpaceshipExterior,
        kSpaceCell,
        kPackInStorage
    };

    // Mirrors Starfield 1.16.244.0 TESObjectCELL flags (+0x48) & interiorData subtype (+0x58 -> +0x68).
    [[nodiscard]] constexpr InteriorCellKind ClassifyCellFlagsAndSubtype(
        std::uint32_t cellFlags,
        bool          hasInteriorData,
        std::uint8_t  subtype) noexcept
    {
        if ((cellFlags & 0x0001u) == 0u) {
            return InteriorCellKind::kNotInterior;
        }
        if ((cellFlags & 0x4000u) != 0u) {
            return InteriorCellKind::kSpaceCell;
        }
        const std::uint8_t st = hasInteriorData ? subtype : 0u;
        if (st == 2u) {
            return InteriorCellKind::kSpaceCell;
        }
        if (st == 3u) {
            return InteriorCellKind::kPackInStorage;
        }
        if (st == 5u) {
            return InteriorCellKind::kSpaceshipInterior;
        }
        if (st == 1u) {
            return ((cellFlags & 0x8000u) != 0u)
                       ? InteriorCellKind::kSpaceshipInterior
                       : InteriorCellKind::kSpaceshipExterior;
        }
        if ((cellFlags & 0x8000u) != 0u) {
            return InteriorCellKind::kSpaceshipInterior;
        }
        if (st == 0u || st == 4u) {
            return InteriorCellKind::kStandardInterior;
        }
        return InteriorCellKind::kUnknown;
    }

    struct ShipTransitionConfig
    {
        bool          landedEnabled{ true };
        bool          homeShipOnly{ true };
        bool          landedCockpitBoard{ true };
        bool          landedCockpitExit{ true };
        bool          dockedEnabled{ true };
        bool          dockedCockpitBoard{ true };
        bool          dockedCockpitReturn{ true };
        bool          horizontalBayWalkThrough{ true };
        bool          horizontalBayReturnView{ true };
        bool          verticalBayApproachPreMount{ true };
        bool          horizontalBayApproachPreMount{ true };
        bool          dockedApproachPreMount{ true };
        float         approachPreMountRadiusMeters{ 18.0f };
        float         approachCancelRadiusMeters{ 28.0f };
        float         dockedPartnerPreMountRadiusMeters{ 45.0f };
        std::uint32_t preMountMinFreeMB{ 1024u };
        bool          keepBayOpenWhileNearShip{ true };
        float         bayKeepOpenRadiusMeters{ 30.0f };
    };

    enum class ShipTransitionDirection : std::uint8_t
    {
        kNone = 0,
        kBoardDoor,
        kBoardCockpit,
        kExitDoor,
        kExitCockpit,
        kDockedBoardDoor,
        kDockedBoardCockpit,
        kDockedReturnDoor,
        kDockedReturnCockpit
    };

    [[nodiscard]] constexpr bool IsLandedExitDirection(ShipTransitionDirection dir) noexcept
    {
        return dir == ShipTransitionDirection::kExitDoor ||
               dir == ShipTransitionDirection::kExitCockpit;
    }

    [[nodiscard]] constexpr std::string_view ToString(ShipTransitionDirection dir) noexcept
    {
        switch (dir) {
        case ShipTransitionDirection::kNone:
            return "None";
        case ShipTransitionDirection::kBoardDoor:
            return "BoardDoor";
        case ShipTransitionDirection::kBoardCockpit:
            return "BoardCockpit";
        case ShipTransitionDirection::kExitDoor:
            return "ExitDoor";
        case ShipTransitionDirection::kExitCockpit:
            return "ExitCockpit";
        case ShipTransitionDirection::kDockedBoardDoor:
            return "DockedBoardDoor";
        case ShipTransitionDirection::kDockedBoardCockpit:
            return "DockedBoardCockpit";
        case ShipTransitionDirection::kDockedReturnDoor:
            return "DockedReturnDoor";
        case ShipTransitionDirection::kDockedReturnCockpit:
            return "DockedReturnCockpit";
        }
        return "Unknown";
    }

    enum class ShipRejectReason : std::uint8_t
    {
        kEligible = 0,
        kDisabled,
        kHooksUnhealthy,
        kBlockingUiOpen,
        kPlayerBusyOrSpaceCombat,
        kNotOwnedHomeShip,
        kShipInvalidOrDisabled,
        kShipInSpace,
        kShipDocked,
        kShipNotLanded,
        kShipNotInExterior,
        kExteriorNotAlive,
        kDestGridNotAttached,
        kDoorLockedOrFlagged,
        kInvalidCellKind,
        kShipNotInSpace,
        kShipNotDocked,
        kShipLanded,
        kDockedPartnerMismatch
    };

    [[nodiscard]] constexpr std::string_view ToString(ShipRejectReason reason) noexcept
    {
        switch (reason) {
        case ShipRejectReason::kEligible:
            return "Eligible";
        case ShipRejectReason::kDisabled:
            return "Disabled";
        case ShipRejectReason::kHooksUnhealthy:
            return "HooksUnhealthy";
        case ShipRejectReason::kBlockingUiOpen:
            return "BlockingUiOpen";
        case ShipRejectReason::kPlayerBusyOrSpaceCombat:
            return "PlayerBusyOrSpaceCombat";
        case ShipRejectReason::kNotOwnedHomeShip:
            return "NotOwnedHomeShip";
        case ShipRejectReason::kShipInvalidOrDisabled:
            return "ShipInvalidOrDisabled";
        case ShipRejectReason::kShipInSpace:
            return "ShipInSpace";
        case ShipRejectReason::kShipDocked:
            return "ShipDocked";
        case ShipRejectReason::kShipNotLanded:
            return "ShipNotLanded";
        case ShipRejectReason::kShipNotInExterior:
            return "ShipNotInExterior";
        case ShipRejectReason::kExteriorNotAlive:
            return "ExteriorNotAlive";
        case ShipRejectReason::kDestGridNotAttached:
            return "DestGridNotAttached";
        case ShipRejectReason::kDoorLockedOrFlagged:
            return "DoorLockedOrFlagged";
        case ShipRejectReason::kInvalidCellKind:
            return "InvalidCellKind";
        case ShipRejectReason::kShipNotInSpace:
            return "ShipNotInSpace";
        case ShipRejectReason::kShipNotDocked:
            return "ShipNotDocked";
        case ShipRejectReason::kShipLanded:
            return "ShipLanded";
        case ShipRejectReason::kDockedPartnerMismatch:
            return "DockedPartnerMismatch";
        }
        return "Unknown";
    }

    struct ShipEligibilityResult
    {
        bool             eligible{ false };
        ShipRejectReason reason{ ShipRejectReason::kDisabled };
    };

    struct LandedShipProbe
    {
        ShipTransitionDirection direction{ ShipTransitionDirection::kNone };

        bool coreHooksHealthy{ false };
        bool shipHelpersVerified{ false };
        bool exitForceLoadHooked{ false };  // PositionPlayer+0x0D3B -> ForceLoadingScreen (required for exits)

        bool spaceshipEditorOpen{ false };
        bool loadingMenuOpen{ false };
        bool faderMenuOpen{ false };
        bool dialogueMenuOpen{ false };
        bool loadingScreenActive{ false };

        bool playerInSpaceCombat{ false };
        bool playerDead{ false };
        bool playerInCombat{ false };
        bool playerInDialogue{ false };

        bool shipRefValid{ false };
        bool shipDisabledOrDeleted{ false };
        bool shipHas3D{ false };
        bool shipIsPlayerHomeShip{ false };
        bool shipInSpace{ false };
        bool shipDocked{ false };
        bool shipIsLanded{ false };
        bool shipIsInExterior{ false };
        bool shipParentCellExteriorAttached{ false };

        std::uint32_t shipWorldSpaceFormId{ 0 };
        std::uint32_t tesWorldSpaceFormId{ 0 };
        bool          destGridCellAttached{ false };
        bool          tesExteriorCenterMatches{ false };

        bool playerInExterior{ false };
        bool playerInSpaceshipInterior{ false };
        bool destIsSpaceshipInterior{ false };
        bool linkedDoorInSpaceshipExterior{ false };
        bool hasTargetFurnHandle{ false };
        bool doorLocked{ false };
        bool hasTransitionCell{ false };
        bool hasNativeNoFade{ false };
    };

    [[nodiscard]] constexpr ShipEligibilityResult EvaluateLandedShipEligibility(
        const LandedShipProbe&      probe,
        const ShipTransitionConfig& cfg) noexcept
    {
        const bool isBoard =
            probe.direction == ShipTransitionDirection::kBoardDoor ||
            probe.direction == ShipTransitionDirection::kBoardCockpit;
        const bool isExit =
            probe.direction == ShipTransitionDirection::kExitDoor ||
            probe.direction == ShipTransitionDirection::kExitCockpit;
        const bool isDoor =
            probe.direction == ShipTransitionDirection::kBoardDoor ||
            probe.direction == ShipTransitionDirection::kExitDoor;

        if (!cfg.landedEnabled) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (probe.direction == ShipTransitionDirection::kBoardCockpit && !cfg.landedCockpitBoard) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (probe.direction == ShipTransitionDirection::kExitCockpit && !cfg.landedCockpitExit) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (!isBoard && !isExit) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }

        if (!probe.coreHooksHealthy || !probe.shipHelpersVerified || (isExit && !probe.exitForceLoadHooked)) {
            return { false, ShipRejectReason::kHooksUnhealthy };
        }

        if (probe.spaceshipEditorOpen || probe.loadingMenuOpen ||
            probe.faderMenuOpen || probe.dialogueMenuOpen || probe.loadingScreenActive) {
            return { false, ShipRejectReason::kBlockingUiOpen };
        }

        if (probe.playerInSpaceCombat || probe.playerDead ||
            (isDoor && (probe.playerInCombat || probe.playerInDialogue))) {
            return { false, ShipRejectReason::kPlayerBusyOrSpaceCombat };
        }

        if (isDoor && (probe.doorLocked || probe.hasTransitionCell || probe.hasNativeNoFade)) {
            return { false, ShipRejectReason::kDoorLockedOrFlagged };
        }
        if (isBoard) {
            if (!probe.playerInExterior || !probe.destIsSpaceshipInterior) {
                return { false, ShipRejectReason::kInvalidCellKind };
            }
            if (probe.direction == ShipTransitionDirection::kBoardCockpit && !probe.hasTargetFurnHandle) {
                return { false, ShipRejectReason::kInvalidCellKind };
            }
        } else {
            if (!probe.playerInSpaceshipInterior) {
                return { false, ShipRejectReason::kInvalidCellKind };
            }
            if (probe.direction == ShipTransitionDirection::kExitDoor && !probe.linkedDoorInSpaceshipExterior) {
                return { false, ShipRejectReason::kInvalidCellKind };
            }
        }

        if (!probe.shipRefValid || probe.shipDisabledOrDeleted || !probe.shipHas3D) {
            return { false, ShipRejectReason::kShipInvalidOrDisabled };
        }
        if (cfg.homeShipOnly && !probe.shipIsPlayerHomeShip) {
            return { false, ShipRejectReason::kNotOwnedHomeShip };
        }
        if (probe.shipInSpace) {
            return { false, ShipRejectReason::kShipInSpace };
        }
        if (probe.shipDocked) {
            return { false, ShipRejectReason::kShipDocked };
        }
        if (!probe.shipIsLanded) {
            return { false, ShipRejectReason::kShipNotLanded };
        }
        if (!probe.shipIsInExterior) {
            return { false, ShipRejectReason::kShipNotInExterior };
        }

        const bool wsMatches =
            (probe.shipWorldSpaceFormId != 0u && probe.shipWorldSpaceFormId == probe.tesWorldSpaceFormId);
        if (!probe.shipParentCellExteriorAttached || !wsMatches) {
            return { false, ShipRejectReason::kExteriorNotAlive };
        }

        if (isExit && (!probe.destGridCellAttached || !probe.tesExteriorCenterMatches)) {
            return { false, ShipRejectReason::kDestGridNotAttached };
        }

        return { true, ShipRejectReason::kEligible };
    }

    struct DockedShipProbe
    {
        ShipTransitionDirection direction{ ShipTransitionDirection::kNone };

        bool coreHooksHealthy{ false };
        bool shipHelpersVerified{ false };
        bool cockpitBoardHooked{ false };
        bool dockedCockpitBoardHooked{ false };

        bool spaceshipEditorOpen{ false };
        bool loadingMenuOpen{ false };
        bool faderMenuOpen{ false };
        bool dialogueMenuOpen{ false };
        bool loadingScreenActive{ false };

        bool playerInSpaceCombat{ false };
        bool playerDead{ false };
        bool playerInDialogue{ false };

        bool homeShipValid{ false };
        bool homeShipDisabledOrDeleted{ false };
        bool homeShipHas3D{ false };
        bool homeShipInSpace{ false };
        bool homeShipDocked{ false };
        bool homeShipLanded{ false };

        bool sourceIsHomeShip{ false };
        bool destIsHomeShip{ false };
        bool partnerShipValid{ false };
        bool dockedPartnerMatches{ false };

        bool sourceCellValid{ false };
        bool destCellValid{ false };
        bool sourceCellAllowedKind{ false };
        bool destCellAllowedKind{ false };
        bool destIsExterior{ false };
        bool sameCell{ false };
        bool hasTargetFurnHandle{ false };
        bool doorLocked{ false };
        bool hasTransitionCell{ false };
        bool hasNativeNoFade{ false };
    };

    [[nodiscard]] constexpr ShipEligibilityResult EvaluateDockedShipEligibility(
        const DockedShipProbe&      probe,
        const ShipTransitionConfig& cfg) noexcept
    {
        const bool isBoard =
            probe.direction == ShipTransitionDirection::kDockedBoardDoor ||
            probe.direction == ShipTransitionDirection::kDockedBoardCockpit;
        const bool isReturn =
            probe.direction == ShipTransitionDirection::kDockedReturnDoor ||
            probe.direction == ShipTransitionDirection::kDockedReturnCockpit;
        const bool usesDoorTeleport =
            probe.direction == ShipTransitionDirection::kDockedBoardDoor ||
            probe.direction == ShipTransitionDirection::kDockedBoardCockpit ||
            probe.direction == ShipTransitionDirection::kDockedReturnDoor;

        if (!cfg.dockedEnabled) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (probe.direction == ShipTransitionDirection::kDockedBoardCockpit && !cfg.dockedCockpitBoard) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (probe.direction == ShipTransitionDirection::kDockedReturnCockpit && !cfg.dockedCockpitReturn) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (!isBoard && !isReturn) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }

        if (!probe.coreHooksHealthy || !probe.shipHelpersVerified) {
            return { false, ShipRejectReason::kHooksUnhealthy };
        }
        if (probe.direction == ShipTransitionDirection::kDockedBoardCockpit && !probe.dockedCockpitBoardHooked) {
            return { false, ShipRejectReason::kHooksUnhealthy };
        }
        if (probe.direction == ShipTransitionDirection::kDockedReturnCockpit && !probe.cockpitBoardHooked) {
            return { false, ShipRejectReason::kHooksUnhealthy };
        }

        if (probe.spaceshipEditorOpen || probe.loadingMenuOpen ||
            probe.faderMenuOpen || probe.dialogueMenuOpen || probe.loadingScreenActive) {
            return { false, ShipRejectReason::kBlockingUiOpen };
        }

        if (probe.playerInSpaceCombat || probe.playerDead || probe.playerInDialogue) {
            return { false, ShipRejectReason::kPlayerBusyOrSpaceCombat };
        }

        if (usesDoorTeleport && (probe.doorLocked || probe.hasTransitionCell || probe.hasNativeNoFade)) {
            return { false, ShipRejectReason::kDoorLockedOrFlagged };
        }
        if (probe.direction == ShipTransitionDirection::kDockedReturnCockpit && !probe.hasTargetFurnHandle) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }
        if (!probe.sourceCellValid || !probe.destCellValid ||
            !probe.sourceCellAllowedKind || !probe.destCellAllowedKind ||
            probe.destIsExterior || probe.sameCell) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }

        if (!probe.homeShipValid || probe.homeShipDisabledOrDeleted || !probe.homeShipHas3D) {
            return { false, ShipRejectReason::kShipInvalidOrDisabled };
        }
        if (probe.homeShipLanded) {
            return { false, ShipRejectReason::kShipLanded };
        }
        if (!probe.homeShipInSpace) {
            return { false, ShipRejectReason::kShipNotInSpace };
        }
        if (!probe.homeShipDocked) {
            return { false, ShipRejectReason::kShipNotDocked };
        }

        if (isBoard) {
            if (!probe.sourceIsHomeShip) {
                return { false, ShipRejectReason::kNotOwnedHomeShip };
            }
            if (probe.destIsHomeShip || !probe.partnerShipValid || !probe.dockedPartnerMatches) {
                return { false, ShipRejectReason::kDockedPartnerMismatch };
            }
        } else {
            if (!probe.destIsHomeShip) {
                return { false, ShipRejectReason::kNotOwnedHomeShip };
            }
            if (probe.sourceIsHomeShip || !probe.partnerShipValid || !probe.dockedPartnerMatches) {
                return { false, ShipRejectReason::kDockedPartnerMismatch };
            }
        }

        return { true, ShipRejectReason::kEligible };
    }

    // Empirical Starfield.esm + BA2 classification of spaceship & starstation doors.
    enum class ShipDoorGeometryClass : std::uint8_t
    {
        kUnknown = 0,
        kHorizontalLandingBay,
        kHorizontalOpenableBulkhead,
        kStaticPlugDockingDoor,
        kVerticalLadderHatch,
        kStarbornSpecial
    };

    struct ShipDoorType
    {
        std::uint32_t         baseFormId{ 0 };
        ShipDoorGeometryClass geometry{ ShipDoorGeometryClass::kUnknown };
        DoorArchetypeInfo     doorway{};  // only for doors the player can walk through
    };

    // The leaves of the openable doors, from their bounds in Starfield.esm: ExLg (Taiyo Ship Bed 200) is 2.40 m wide and
    // ExSm (Stroud Stability Pro) 1.71 m.
    inline constexpr DoorArchetypeInfo kExLgDoorway{ .thinAxis = DoorThinAxis::kLocalY, .planeOffsetLocal = 0.570f };
    inline constexpr DoorArchetypeInfo kExSmDoorway{ .thinAxis = DoorThinAxis::kLocalX, .planeOffsetLocal = 0.639f };
    // The two exterior ones are each used by a single bay design, which fixes their distance to the seam.
    inline constexpr DoorArchetypeInfo kExLgBayDoorway{
        .thinAxis = DoorThinAxis::kLocalY, .planeOffsetLocal = 0.570f, .seamOffsetLocal = -0.60f, .seamFloorLocal = 0.09f
    };
    inline constexpr DoorArchetypeInfo kExSmBayDoorway{
        .thinAxis = DoorThinAxis::kLocalX, .planeOffsetLocal = 0.639f, .seamOffsetLocal = -0.20f, .seamFloorLocal = 0.01f
    };

    inline constexpr auto kShipDoorTypes = std::to_array<ShipDoorType>({
        // Horizontal landing bays: Taiyo Ship Bed 200 Fore/Aft, Stroud Stability Pro Port/Stbd, ship exterior bulkheads
        { 0x001721E1u, ShipDoorGeometryClass::kHorizontalLandingBay, kExLgBayDoorway },  // ShpGenIntPerSmWallMid_ExLg_LandingBayDoor01_LoadExterior
        { 0x001FCA00u, ShipDoorGeometryClass::kHorizontalLandingBay, kExLgDoorway },     // ShpGenIntPerSmWallMid_ExLg_LandingBayDoor01_Load
        { 0x0016C025u, ShipDoorGeometryClass::kHorizontalLandingBay, kExSmBayDoorway },  // ShpGenIntPerSmWallMid_ExSm_LandingBayDoor01_LoadExterior
        { 0x001FCA01u, ShipDoorGeometryClass::kHorizontalLandingBay, kExSmDoorway },     // ShpGenIntPerSmWallMid_ExSm_LandingBayDoor01_Load
        { 0x000F009Du, ShipDoorGeometryClass::kHorizontalLandingBay, kExLgDoorway },     // ShipExtDoor_ShpGenIntPerSmWallMid_ExLg_Door01_Load
        { 0x000F009Eu, ShipDoorGeometryClass::kHorizontalLandingBay, kExSmDoorway },     // ShipExtDoor_ShpGenIntPerSmWallMid_ExSm_Door01_Load

        // Openable horizontal ship bulkheads
        { 0x0021A34Fu, ShipDoorGeometryClass::kHorizontalOpenableBulkhead, kExLgDoorway },  // ShpGenIntPerSmWallMid_ExLg_Door01_Load
        { 0x0021A34Eu, ShipDoorGeometryClass::kHorizontalOpenableBulkhead, kExSmDoorway },  // ShpGenIntPerSmWallMid_ExSm_Door01_Load

        // Docking doors in walls. They only unlatch, and there is solid wall right behind them.
        { 0x00169FABu, ShipDoorGeometryClass::kStaticPlugDockingDoor },  // ShpGenIntPerSmWallMid_ExLg_DockingDoor01_Load
        { 0x0005E82Fu, ShipDoorGeometryClass::kStaticPlugDockingDoor },  // ShpGenIntPerSmWallMid_ExSm_DockingDoor01_Load
        { 0x00001B9Eu, ShipDoorGeometryClass::kStaticPlugDockingDoor },  // ShpGenIntPerSmWallMid_ExLg_DockingDoor01_Load_AlwaysRed
        { 0x0003E236u, ShipDoorGeometryClass::kStaticPlugDockingDoor },  // UC01_ExLg_DockingDoor01_Load

        // Vertical floor/ceiling ladder hatches (Nova NG-6, Deimos 120LD, Hope 4, top/bottom dockers)
        { 0x00144F85u, ShipDoorGeometryClass::kVerticalLadderHatch },  // ShipFloorLoadHatch
        { 0x00144F86u, ShipDoorGeometryClass::kVerticalLadderHatch },  // ShipExtDoor_ShipCeilingLoadHatch
        { 0x00009CF4u, ShipDoorGeometryClass::kVerticalLadderHatch },  // ShipDockingHatchCeiling01
        { 0x00205AA6u, ShipDoorGeometryClass::kVerticalLadderHatch },  // ShipDockingHatchFloor
        { 0x00051CE8u, ShipDoorGeometryClass::kVerticalLadderHatch },  // ShipLDDoorFloor01
        { 0x0000B7D3u, ShipDoorGeometryClass::kVerticalLadderHatch },  // ShipLDMidSock1
        { 0x00010064u, ShipDoorGeometryClass::kVerticalLadderHatch },  // ShipRotoLiftDoor

        // Starborn invisible / special portals
        { 0x00010825u, ShipDoorGeometryClass::kStarbornSpecial },  // StarbornShipExt_InvisibleDoor01_Load01
        { 0x003DA141u, ShipDoorGeometryClass::kStarbornSpecial },  // StarbornShipInt_Door02_Load01
        { 0x003DA13Fu, ShipDoorGeometryClass::kStarbornSpecial },  // StarbornShipInt_Door01_Load01
        { 0x0003EEA7u, ShipDoorGeometryClass::kStarbornSpecial },  // StarbornTempleDoor_04
    });

    [[nodiscard]] constexpr ShipDoorType FindShipDoorType(std::uint32_t baseFormId) noexcept
    {
        const auto found = std::ranges::find(kShipDoorTypes, baseFormId, &ShipDoorType::baseFormId);
        return found != kShipDoorTypes.end() ? *found : ShipDoorType{};
    }

    [[nodiscard]] constexpr ShipDoorGeometryClass ClassifyShipDoorGeometry(std::uint32_t baseFormId) noexcept
    {
        return FindShipDoorType(baseFormId).geometry;
    }

    [[nodiscard]] constexpr DoorArchetypeInfo GetShipDoorArchetypeGeometry(std::uint32_t baseFormId) noexcept
    {
        return FindShipDoorType(baseFormId).doorway;
    }

    [[nodiscard]] constexpr bool IsOpenableHorizontalShipDoor(std::uint32_t baseFormId) noexcept
    {
        const auto cls = ClassifyShipDoorGeometry(baseFormId);
        return cls == ShipDoorGeometryClass::kHorizontalLandingBay ||
               cls == ShipDoorGeometryClass::kHorizontalOpenableBulkhead;
    }

    // Load-time AnimGraph redirect gate (SimpleOpenClose*_Load.agx -> SimpleOpenClose01.agx).
    [[nodiscard]] constexpr bool ShouldRedirectShipDoorAnimGraph(
        std::uint32_t baseFormId,
        bool          pluginEnabled,
        bool          landedEnabled) noexcept
    {
        return pluginEnabled && landedEnabled && IsOpenableHorizontalShipDoor(baseFormId);
    }

    enum class ShipWalkThroughRejectReason : std::uint8_t
    {
        kEligible = 0,
        kDisabledByConfig,
        kBaseShipTransitionIneligible,
        kSubSceneHelpersUnverified,
        kStaticPlugDockingDoor,
        kVerticalLadderHatch,
        kStarbornSpecialDoor,
        kUnknownOrUnsupportedDoorGeometry,
        kAsymmetricPartnerDoor,
        kLowMemoryForShipPreMount
    };

    [[nodiscard]] constexpr std::string_view ToString(ShipWalkThroughRejectReason reason) noexcept
    {
        switch (reason) {
        case ShipWalkThroughRejectReason::kEligible:
            return "Eligible";
        case ShipWalkThroughRejectReason::kDisabledByConfig:
            return "DisabledByConfig";
        case ShipWalkThroughRejectReason::kBaseShipTransitionIneligible:
            return "BaseShipTransitionIneligible";
        case ShipWalkThroughRejectReason::kSubSceneHelpersUnverified:
            return "SubSceneHelpersUnverified";
        case ShipWalkThroughRejectReason::kStaticPlugDockingDoor:
            return "StaticPlugDockingDoor";
        case ShipWalkThroughRejectReason::kVerticalLadderHatch:
            return "VerticalLadderHatch";
        case ShipWalkThroughRejectReason::kStarbornSpecialDoor:
            return "StarbornSpecialDoor";
        case ShipWalkThroughRejectReason::kUnknownOrUnsupportedDoorGeometry:
            return "UnknownOrUnsupportedDoorGeometry";
        case ShipWalkThroughRejectReason::kAsymmetricPartnerDoor:
            return "AsymmetricPartnerDoor";
        case ShipWalkThroughRejectReason::kLowMemoryForShipPreMount:
            return "LowMemoryForShipPreMount";
        }
        return "Unknown";
    }

    struct ShipWalkThroughEligibilityInput
    {
        ShipTransitionDirection direction{ ShipTransitionDirection::kNone };
        bool                    pluginEnabled{ false };
        bool                    baseShipEligible{ false };
        bool                    subSceneHelpersVerified{ false };
        bool                    shipSubSceneAlreadyMounted{ false };
        std::uint32_t           doorABaseFormId{ 0 };
        std::uint32_t           doorBBaseFormId{ 0 };
        std::uint64_t           availPhysMB{ 0 };
    };

    struct ShipWalkThroughEligibilityResult
    {
        bool                        eligible{ false };
        ShipWalkThroughRejectReason reason{ ShipWalkThroughRejectReason::kDisabledByConfig };
    };

    [[nodiscard]] constexpr ShipWalkThroughEligibilityResult EvaluateShipWalkThroughEligibility(
        const ShipWalkThroughEligibilityInput& input,
        const ShipTransitionConfig&            cfg) noexcept
    {
        // Docked airlocks have no corridor that lines up with the other side, so they always stay instant.
        const bool isLandedDoor =
            input.direction == ShipTransitionDirection::kBoardDoor ||
            input.direction == ShipTransitionDirection::kExitDoor;

        if (!input.pluginEnabled || !isLandedDoor) {
            return { false, ShipWalkThroughRejectReason::kDisabledByConfig };
        }
        if (!cfg.horizontalBayWalkThrough) {
            return { false, ShipWalkThroughRejectReason::kDisabledByConfig };
        }
        if (!input.baseShipEligible) {
            return { false, ShipWalkThroughRejectReason::kBaseShipTransitionIneligible };
        }

        const auto clsA = ClassifyShipDoorGeometry(input.doorABaseFormId);
        const auto clsB = ClassifyShipDoorGeometry(input.doorBBaseFormId);

        auto rejectClass = [](ShipDoorGeometryClass cls) noexcept -> ShipWalkThroughRejectReason {
            switch (cls) {
            case ShipDoorGeometryClass::kStaticPlugDockingDoor:
                return ShipWalkThroughRejectReason::kStaticPlugDockingDoor;
            case ShipDoorGeometryClass::kVerticalLadderHatch:
                return ShipWalkThroughRejectReason::kVerticalLadderHatch;
            case ShipDoorGeometryClass::kStarbornSpecial:
                return ShipWalkThroughRejectReason::kStarbornSpecialDoor;
            default:
                return ShipWalkThroughRejectReason::kUnknownOrUnsupportedDoorGeometry;
            }
        };

        if (!IsOpenableHorizontalShipDoor(input.doorABaseFormId)) {
            return { false, rejectClass(clsA) };
        }
        if (input.doorBBaseFormId == 0u) {
            return { false, ShipWalkThroughRejectReason::kUnknownOrUnsupportedDoorGeometry };
        }
        if (!IsOpenableHorizontalShipDoor(input.doorBBaseFormId)) {
            return { false,
                (clsB == ShipDoorGeometryClass::kVerticalLadderHatch ||
                 clsB == ShipDoorGeometryClass::kStaticPlugDockingDoor ||
                 clsB == ShipDoorGeometryClass::kStarbornSpecial)
                    ? ShipWalkThroughRejectReason::kAsymmetricPartnerDoor
                    : ShipWalkThroughRejectReason::kUnknownOrUnsupportedDoorGeometry };
        }

        if (input.direction == ShipTransitionDirection::kBoardDoor && !input.shipSubSceneAlreadyMounted) {
            if (!input.subSceneHelpersVerified) {
                return { false, ShipWalkThroughRejectReason::kSubSceneHelpersUnverified };
            }
            if (cfg.preMountMinFreeMB > 0u && input.availPhysMB < cfg.preMountMinFreeMB) {
                return { false, ShipWalkThroughRejectReason::kLowMemoryForShipPreMount };
            }
        }

        return { true, ShipWalkThroughRejectReason::kEligible };
    }

    // Stroud-Eklund Stability Pro exterior hull shells have an opaque inward backwall facing the hab.
    // Visually hiding only this outer shell while looking out an open interior bay door reveals the lit bay + ramp.
    [[nodiscard]] constexpr bool IsStroudBayUncutHullShellBase(std::uint32_t baseFormId) noexcept
    {
        return baseFormId == 0x001A1D8Eu ||  // SMOD_Bay_Stroud_StabilityPro_Stbd (MSTT)
               baseFormId == 0x001A1D8Fu;    // SMOD_Bay_Stroud_StabilityPro_Port (MSTT)
    }

    [[nodiscard]] constexpr bool ShouldDeferShipDetachOnExitReturn(
        const ShipTransitionConfig& cfg,
        bool                        pluginEnabled,
        bool                        isLandedShipWalkThroughExit,
        bool                        detachHookInstalled,
        std::uint32_t               shipHandle) noexcept
    {
        return pluginEnabled && cfg.landedEnabled && cfg.horizontalBayWalkThrough && cfg.horizontalBayReturnView &&
               isLandedShipWalkThroughExit && detachHookInstalled && shipHandle != 0u;
    }

    enum class ShipApproachPreMountKind : std::uint8_t
    {
        kNone = 0,
        kLandedVerticalBay,
        kLandedHorizontalBay,
        kDockedBoardPartner,
        kDockedReturnHome
    };

    [[nodiscard]] constexpr std::string_view ToString(ShipApproachPreMountKind kind) noexcept
    {
        switch (kind) {
        case ShipApproachPreMountKind::kNone:
            return "None";
        case ShipApproachPreMountKind::kLandedVerticalBay:
            return "LandedVerticalBay";
        case ShipApproachPreMountKind::kLandedHorizontalBay:
            return "LandedHorizontalBay";
        case ShipApproachPreMountKind::kDockedBoardPartner:
            return "DockedBoardPartner";
        case ShipApproachPreMountKind::kDockedReturnHome:
            return "DockedReturnHome";
        }
        return "Unknown";
    }

    enum class ShipApproachRejectReason : std::uint8_t
    {
        kEligible = 0,
        kDisabledByConfig,
        kHooksOrHelpersUnverified,
        kBlockingUiOrBusy,
        kInSpaceCombat,
        kInvalidShipState,
        kNotVerticalHatch,
        kUnsupportedBayDoor,
        kDoorLocked,
        kDestNotSpaceshipInterior,
        kOutOfTriggerRadius,
        kLowMemory,
        kAlreadyMounted
    };

    [[nodiscard]] constexpr std::string_view ToString(ShipApproachRejectReason reason) noexcept
    {
        switch (reason) {
        case ShipApproachRejectReason::kEligible:
            return "Eligible";
        case ShipApproachRejectReason::kDisabledByConfig:
            return "DisabledByConfig";
        case ShipApproachRejectReason::kHooksOrHelpersUnverified:
            return "HooksOrHelpersUnverified";
        case ShipApproachRejectReason::kBlockingUiOrBusy:
            return "BlockingUiOrBusy";
        case ShipApproachRejectReason::kInSpaceCombat:
            return "InSpaceCombat";
        case ShipApproachRejectReason::kInvalidShipState:
            return "InvalidShipState";
        case ShipApproachRejectReason::kNotVerticalHatch:
            return "NotVerticalHatch";
        case ShipApproachRejectReason::kUnsupportedBayDoor:
            return "UnsupportedBayDoor";
        case ShipApproachRejectReason::kDoorLocked:
            return "DoorLocked";
        case ShipApproachRejectReason::kDestNotSpaceshipInterior:
            return "DestNotSpaceshipInterior";
        case ShipApproachRejectReason::kOutOfTriggerRadius:
            return "OutOfTriggerRadius";
        case ShipApproachRejectReason::kLowMemory:
            return "LowMemory";
        case ShipApproachRejectReason::kAlreadyMounted:
            return "AlreadyMounted";
        }
        return "Unknown";
    }

    struct ShipApproachPreMountInput
    {
        ShipApproachPreMountKind kind{ ShipApproachPreMountKind::kNone };
        bool                     pluginEnabled{ false };
        bool                     coreHooksHealthy{ false };
        bool                     shipHelpersVerified{ false };
        bool                     subSceneHelpersVerified{ false };
        bool                     saveInternalHooked{ false };
        bool                     blockingUiOpen{ false };
        bool                     playerBusy{ false };
        bool                     playerInSpaceCombat{ false };
        bool                     shipStateValid{ false };
        std::uint32_t            doorBaseFormId{ 0 };
        bool                     doorLocked{ false };
        bool                     destIsSpaceshipInterior{ false };
        bool                     destAlreadyMounted{ false };
        float                    distMeters{ 999.0f };
        std::uint64_t            availPhysMB{ 0 };
    };

    struct ShipApproachPreMountResult
    {
        bool                     eligible{ false };
        ShipApproachRejectReason reason{ ShipApproachRejectReason::kDisabledByConfig };
        bool                     adopt{ false };  // already mounted with no owner: take it over instead of mounting
    };

    // False for a distance that is not a number, which a broken position leads to.
    [[nodiscard]] constexpr bool IsWithinMeters(float distMeters, float radiusMeters) noexcept
    {
        return distMeters >= 0.0f && distMeters <= radiusMeters;
    }

    [[nodiscard]] constexpr float EffectiveShipApproachCancelRadius(
        ShipApproachPreMountKind    kind,
        const ShipTransitionConfig& cfg) noexcept
    {
        if (kind == ShipApproachPreMountKind::kDockedBoardPartner) {
            const float r = cfg.dockedPartnerPreMountRadiusMeters + 10.0f;
            return (r > 55.0f) ? r : 55.0f;
        }
        const float minCancel = cfg.approachPreMountRadiusMeters + 2.0f;
        float       cancel = (cfg.approachCancelRadiusMeters >= minCancel) ? cfg.approachCancelRadiusMeters : minCancel;
        if (cfg.keepBayOpenWhileNearShip &&
            (kind == ShipApproachPreMountKind::kLandedVerticalBay ||
             kind == ShipApproachPreMountKind::kLandedHorizontalBay)) {
            const float keepCancel = cfg.bayKeepOpenRadiusMeters + 4.0f;
            if (keepCancel > cancel) {
                cancel = keepCancel;
            }
        }
        return cancel;
    }

    [[nodiscard]] constexpr ShipApproachPreMountResult EvaluateShipApproachPreMount(
        const ShipApproachPreMountInput& input,
        const ShipTransitionConfig&      cfg) noexcept
    {
        if (!input.pluginEnabled || input.kind == ShipApproachPreMountKind::kNone) {
            return { false, ShipApproachRejectReason::kDisabledByConfig };
        }
        if (input.kind == ShipApproachPreMountKind::kLandedVerticalBay) {
            if (!cfg.landedEnabled || !cfg.verticalBayApproachPreMount) {
                return { false, ShipApproachRejectReason::kDisabledByConfig };
            }
        } else if (input.kind == ShipApproachPreMountKind::kLandedHorizontalBay) {
            if (!cfg.landedEnabled || !cfg.horizontalBayWalkThrough || !cfg.horizontalBayApproachPreMount) {
                return { false, ShipApproachRejectReason::kDisabledByConfig };
            }
        } else {
            if (!cfg.dockedEnabled || !cfg.dockedApproachPreMount) {
                return { false, ShipApproachRejectReason::kDisabledByConfig };
            }
        }

        if (!input.coreHooksHealthy || !input.shipHelpersVerified ||
            !input.subSceneHelpersVerified || !input.saveInternalHooked) {
            return { false, ShipApproachRejectReason::kHooksOrHelpersUnverified };
        }
        if (input.blockingUiOpen || input.playerBusy) {
            return { false, ShipApproachRejectReason::kBlockingUiOrBusy };
        }
        if (input.playerInSpaceCombat) {
            return { false, ShipApproachRejectReason::kInSpaceCombat };
        }
        if (!input.shipStateValid) {
            return { false, ShipApproachRejectReason::kInvalidShipState };
        }
        if (input.doorLocked) {
            return { false, ShipApproachRejectReason::kDoorLocked };
        }
        if (input.kind == ShipApproachPreMountKind::kLandedVerticalBay &&
            ClassifyShipDoorGeometry(input.doorBaseFormId) != ShipDoorGeometryClass::kVerticalLadderHatch) {
            return { false, ShipApproachRejectReason::kNotVerticalHatch };
        }
        if (input.kind == ShipApproachPreMountKind::kLandedHorizontalBay &&
            !IsOpenableHorizontalShipDoor(input.doorBaseFormId)) {
            return { false, ShipApproachRejectReason::kUnsupportedBayDoor };
        }
        if (!input.destIsSpaceshipInterior) {
            return { false, ShipApproachRejectReason::kDestNotSpaceshipInterior };
        }
        // The engine mounts docked interiors itself, but never a landed ship's while the player is outside. One found
        // mounted there was left behind by an unload that came while it was still streaming in.
        const bool landed = input.kind == ShipApproachPreMountKind::kLandedVerticalBay ||
                            input.kind == ShipApproachPreMountKind::kLandedHorizontalBay;
        if (input.destAlreadyMounted && !landed) {
            return { false, ShipApproachRejectReason::kAlreadyMounted };
        }

        const float triggerRadius = (input.kind == ShipApproachPreMountKind::kDockedBoardPartner)
                                        ? cfg.dockedPartnerPreMountRadiusMeters
                                        : cfg.approachPreMountRadiusMeters;
        if (!IsWithinMeters(input.distMeters, triggerRadius)) {
            return { false, ShipApproachRejectReason::kOutOfTriggerRadius };
        }
        if (input.destAlreadyMounted) {
            return { true, ShipApproachRejectReason::kEligible, true };
        }
        if (cfg.preMountMinFreeMB > 0u && input.availPhysMB < cfg.preMountMinFreeMB) {
            return { false, ShipApproachRejectReason::kLowMemory };
        }

        return { true, ShipApproachRejectReason::kEligible };
    }

    [[nodiscard]] constexpr bool ShouldCancelShipApproachPreMount(
        ShipApproachPreMountKind    kind,
        bool                        featureEnabled,
        bool                        stillValidState,
        bool                        blockingUiOpen,
        bool                        playerInSpaceCombat,
        bool                        playerInsideManagedCell,
        float                       distMeters,
        const ShipTransitionConfig& cfg) noexcept
    {
        if (playerInsideManagedCell) {
            return false;
        }
        if (kind == ShipApproachPreMountKind::kNone ||
            !featureEnabled ||
            !stillValidState ||
            blockingUiOpen ||
            playerInSpaceCombat) {
            return true;
        }
        return !IsWithinMeters(distMeters, EffectiveShipApproachCancelRadius(kind, cfg));
    }

    // The engine ignores an unload while the interior is still streaming in, then mounts it with no owner. Walking away
    // can wait for that to finish. The limit covers a load that never does.
    inline constexpr double kMaxMountWaitMs = 15000.0;

    [[nodiscard]] constexpr bool ShouldWaitForMountBeforeDetach(
        bool   onlyWalkedAway,
        bool   mounted,
        double msSinceMountRequest) noexcept
    {
        return onlyWalkedAway && !mounted && msSinceMountRequest < kMaxMountWaitMs;
    }

    // Pure policy for deferring bSaveOnTravel autosaves until an open bay doorway has cleared.
    enum class DeferredTravelAutosaveAction : std::uint8_t
    {
        kWait = 0,
        kFlushNow
    };

    inline constexpr double kDeferredAutosaveGraceAfterClearMs = 600.0;
    inline constexpr double kDeferredAutosaveMaxHoldMs = 15000.0;

    [[nodiscard]] constexpr DeferredTravelAutosaveAction EvaluateDeferredTravelAutosave(
        bool   deferEnabled,
        bool   doorwayActive,
        double msSinceDoorwayClear,
        double totalElapsedMs,
        bool   inMenuOrLoading,
        bool   playerDead) noexcept
    {
        if (inMenuOrLoading || playerDead) {
            return DeferredTravelAutosaveAction::kWait;
        }
        if (!deferEnabled) {
            return DeferredTravelAutosaveAction::kFlushNow;
        }
        if (!doorwayActive && msSinceDoorwayClear >= kDeferredAutosaveGraceAfterClearMs) {
            return DeferredTravelAutosaveAction::kFlushNow;
        }
        if (totalElapsedMs >= kDeferredAutosaveMaxHoldMs) {
            return DeferredTravelAutosaveAction::kFlushNow;
        }
        return DeferredTravelAutosaveAction::kWait;
    }

    // Suppress NPC activation of a ship bay door currently held open for walk-through or return view.
    [[nodiscard]] constexpr bool ShouldSuppressNpcDoorActivate(
        std::uint32_t activatedDoorId,
        bool          walkThroughActive,
        std::uint32_t walkThroughDoorAId,
        std::uint32_t walkThroughDoorBId,
        bool          arrivalDoorActive,
        std::uint32_t arrivalDoorBId) noexcept
    {
        if (activatedDoorId == 0u) {
            return false;
        }
        if (walkThroughActive &&
            (activatedDoorId == walkThroughDoorAId || activatedDoorId == walkThroughDoorBId)) {
            return true;
        }
        return arrivalDoorActive && activatedDoorId == arrivalDoorBId;
    }

    // Engine-free 1-2 frame countdown tracker for Frame-0 exposure / shadow / GI arrival snap.
    struct VisualSnapTickPlan
    {
        bool reArmInitHistory{ false };
        bool restorePreExposure{ false };
        bool restoreShadowGi{ false };
    };

    struct VisualSnapRestorePlan
    {
        bool restorePreExposure{ false };
        bool restoreShadowGi{ false };
    };

    struct VisualSnapTracker
    {
        static constexpr std::uint32_t kBoostStaticShadowCount = 24u;
        static constexpr float         kBoostDynShadowFadeSec = 0.0f;
        static constexpr std::uint32_t kBoostGiConvergeCount = 16u;

        bool          active{ false };
        bool          restartsExposure{ false };
        std::uint32_t preExposureFramesLeft{ 0u };
        std::uint32_t shadowGiFramesLeft{ 0u };
        bool          preExposureOverridden{ false };
        bool          shadowGiOverridden{ false };
        std::uint8_t  savedPreExposure{ 1u };
        std::uint32_t savedStaticShadowCount{ 2u };
        float         savedDynShadowFadeSec{ 0.75f };
        std::uint32_t savedGiConvergeCount{ 3u };

        constexpr void Arm(bool restartExposure) noexcept
        {
            active = true;
            restartsExposure = restartExposure;
            shadowGiFramesLeft = 2u;
            if (restartExposure) {
                preExposureFramesLeft = 1u;
            }
        }

        [[nodiscard]] constexpr VisualSnapTickPlan TickFrame() noexcept
        {
            VisualSnapTickPlan plan{};
            if (!active) {
                return plan;
            }
            if (preExposureFramesLeft > 0u) {
                --preExposureFramesLeft;
                if (preExposureFramesLeft == 0u && preExposureOverridden) {
                    plan.restorePreExposure = true;
                    preExposureOverridden = false;
                }
            }
            if (shadowGiFramesLeft > 0u) {
                --shadowGiFramesLeft;
                if (shadowGiFramesLeft == 1u) {
                    plan.reArmInitHistory = restartsExposure;
                }
                if (shadowGiFramesLeft == 0u && shadowGiOverridden) {
                    plan.restoreShadowGi = true;
                    shadowGiOverridden = false;
                }
            }
            if (preExposureFramesLeft == 0u && shadowGiFramesLeft == 0u) {
                active = false;
            }
            return plan;
        }

        [[nodiscard]] constexpr VisualSnapRestorePlan ForceRestore() noexcept
        {
            VisualSnapRestorePlan plan{};
            plan.restorePreExposure = preExposureOverridden;
            plan.restoreShadowGi = shadowGiOverridden;
            active = false;
            preExposureFramesLeft = 0u;
            shadowGiFramesLeft = 0u;
            preExposureOverridden = false;
            shadowGiOverridden = false;
            return plan;
        }
    };

    // How much of the new place's lighting shows, this long after the first picture of it. Starts and ends gently.
    [[nodiscard]] constexpr float LightingBlendShare(float seconds) noexcept
    {
        constexpr float kBlendSeconds = 0.6f;
        const float     t = std::clamp(seconds / kBlendSeconds, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    // The color grading tables the renderer mixes by weight, laid out like the game's. Every place needs a loaded table,
    // also the ones without weight, or the game leaves the whole change out.
    struct ColorGrade
    {
        std::array<float, 4>       weights{};
        std::array<const void*, 4> tables{};
    };

    [[nodiscard]] constexpr ColorGrade MixColorGrades(const ColorGrade& from, const ColorGrade& to, float shareOfTo) noexcept
    {
        struct Entry
        {
            float       weight{ 0.0f };
            const void* table{ nullptr };
        };
        std::array<Entry, 8> entries{};
        std::size_t          count = 0u;
        float                total = 0.0f;

        const auto add = [&](const ColorGrade& grade, float share) {
            for (std::size_t i = 0u; i < grade.weights.size(); ++i) {
                const float weight = grade.weights[i] * share;
                if (weight <= 0.0f || !grade.tables[i]) {
                    continue;
                }
                total += weight;
                const auto known = std::find_if(entries.begin(), entries.begin() + count,
                    [&](const Entry& entry) { return entry.table == grade.tables[i]; });
                known->weight += weight;
                if (known == entries.begin() + count) {
                    known->table = grade.tables[i];
                    ++count;
                }
            }
        };
        add(to, shareOfTo);
        add(from, 1.0f - shareOfTo);
        if (count == 0u) {
            return to;
        }

        // Two places can use more tables than fit. The strongest then make up for the rest.
        ColorGrade mixed{};
        std::sort(entries.begin(), entries.begin() + count, [](const Entry& a, const Entry& b) { return a.weight > b.weight; });
        float kept = 0.0f;
        for (std::size_t i = 0u; i < mixed.weights.size(); ++i) {
            mixed.weights[i] = entries[i].weight;
            mixed.tables[i] = i < count ? entries[i].table : entries[0].table;
            kept += entries[i].weight;
        }
        for (float& weight : mixed.weights) {
            weight *= total / kept;
        }
        return mixed;
    }
}
