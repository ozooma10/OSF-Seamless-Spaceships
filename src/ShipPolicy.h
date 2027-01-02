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
        // Part of a ship or starstation that the game goes to as if it were any other place: it unloads what is around the ship
        // on the way in and loads it again on the way out. Some quest ships and stations have these.
        kSpaceshipDungeon,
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
            return InteriorCellKind::kSpaceshipDungeon;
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
        bool landedEnabled{ true };
        bool dockedEnabled{ true };
        bool dockedAirlock{ false };
        bool horizontalBayWalkThrough{ true };
        bool bayAirlock{ true };
        bool ladderHatchClimb{ true };
        bool ladderHatchAutoClimb{ false };
        bool ladderHatchJumpPrompt{ true };
        bool performanceMode{ false };

        bool operator==(const ShipTransitionConfig&) const = default;
    };

    [[nodiscard]] constexpr bool IsDockedAirlockEnabled(bool pluginEnabled, const ShipTransitionConfig& cfg) noexcept
    {
        return pluginEnabled && cfg.dockedEnabled && cfg.dockedAirlock;
    }

    // The physical memory that has to be free before a ship interior is loaded ahead.
    inline constexpr std::uint64_t kPreMountMinFreeMB = 1024u;

    // The landed radius only selects candidates. Movement toward the entrance decides when to load.
    inline constexpr float kLandedPreMountRadiusMeters = 12.0f;
    inline constexpr float kLandedCancelRadiusMeters = 34.0f;  // immediate cleanup after moving far away
    inline constexpr float kDockedHomePreMountRadiusMeters = 18.0f;
    inline constexpr float kDockedHomeCancelRadiusMeters = 28.0f;

    // The same for the starstation that the player's own ship is docked to.
    inline constexpr float kDockedPartnerPreMountRadiusMeters = 45.0f;
    inline constexpr float kDockedPartnerCancelRadiusMeters = 55.0f;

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

    [[nodiscard]] constexpr bool IsLandedDoorDirection(ShipTransitionDirection dir) noexcept
    {
        return dir == ShipTransitionDirection::kBoardDoor ||
               dir == ShipTransitionDirection::kExitDoor;
    }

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
        kBlockingUiOpen,
        kPlayerBusyOrSpaceCombat,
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
        case ShipRejectReason::kBlockingUiOpen:
            return "BlockingUiOpen";
        case ShipRejectReason::kPlayerBusyOrSpaceCombat:
            return "PlayerBusyOrSpaceCombat";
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

        bool spaceshipEditorOpen{ false };
        bool loadingMenuOpen{ false };
        bool faderMenuOpen{ false };
        bool dialogueMenuOpen{ false };
        bool loadingScreenActive{ false };

        bool playerInSpaceCombat{ false };
        bool playerDead{ false };
        bool playerInDialogue{ false };

        bool shipRefValid{ false };
        bool shipDisabledOrDeleted{ false };
        bool shipHas3D{ false };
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
        bool doorBarred{ false };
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
        const bool isDoor = IsLandedDoorDirection(probe.direction);

        if (!cfg.landedEnabled) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (!isBoard && !isExit) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }

        if (probe.spaceshipEditorOpen || probe.loadingMenuOpen ||
            probe.faderMenuOpen || probe.dialogueMenuOpen || probe.loadingScreenActive) {
            return { false, ShipRejectReason::kBlockingUiOpen };
        }

        if (probe.playerInSpaceCombat || probe.playerDead || (isDoor && probe.playerInDialogue)) {
            return { false, ShipRejectReason::kPlayerBusyOrSpaceCombat };
        }

        if (isDoor && (probe.doorBarred || probe.hasTransitionCell || probe.hasNativeNoFade)) {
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

        bool spaceshipEditorOpen{ false };
        bool loadingMenuOpen{ false };
        bool faderMenuOpen{ false };
        bool dialogueMenuOpen{ false };
        bool loadingScreenActive{ false };

        bool playerInSpaceCombat{ false };
        bool playerDead{ false };
        bool playerInDialogue{ false };

        // The ships that the two cells belong to, and the ones those are docked to. 0 means none.
        std::uint32_t sourceShipFormId{ 0 };
        std::uint32_t destShipFormId{ 0 };
        std::uint32_t sourceDockedToFormId{ 0 };
        std::uint32_t destDockedToFormId{ 0 };

        // Of the player's own ship when it is one of the two, otherwise of the one they are in
        bool shipDisabledOrDeleted{ false };
        bool shipHas3D{ false };
        bool shipInSpace{ false };
        bool shipLanded{ false };

        bool sourceIsSpaceshipInterior{ false };
        bool destIsSpaceshipInterior{ false };
        bool hasTargetFurnHandle{ false };
        bool doorBarred{ false };
        bool hasTransitionCell{ false };
        bool hasNativeNoFade{ false };
    };

    [[nodiscard]] constexpr ShipTransitionDirection ResolveDockedDirection(
        ShipTransitionDirection requested, bool destinationIsHome) noexcept
    {
        // Cockpit requests already have an explicit direction.
        return requested == ShipTransitionDirection::kDockedBoardDoor && destinationIsHome
                   ? ShipTransitionDirection::kDockedReturnDoor : requested;
    }

    // Whether the way leads from one ship into the one it is docked to. A station's own doors do not, because they have the
    // station on both sides.
    [[nodiscard]] constexpr bool LeadsToDockedShip(const DockedShipProbe& probe) noexcept
    {
        if (probe.sourceShipFormId == 0u || probe.destShipFormId == 0u || probe.sourceShipFormId == probe.destShipFormId) {
            return false;
        }
        // Only the ship that did the docking may name the other one.
        return probe.sourceDockedToFormId == probe.destShipFormId || probe.destDockedToFormId == probe.sourceShipFormId;
    }

    [[nodiscard]] constexpr ShipEligibilityResult EvaluateDockedShipEligibility(
        const DockedShipProbe&      probe,
        const ShipTransitionConfig& cfg) noexcept
    {
        const bool isReturnCockpit = probe.direction == ShipTransitionDirection::kDockedReturnCockpit;
        const bool usesDoorTeleport =
            probe.direction == ShipTransitionDirection::kDockedBoardDoor ||
            probe.direction == ShipTransitionDirection::kDockedBoardCockpit ||
            probe.direction == ShipTransitionDirection::kDockedReturnDoor;

        if (!cfg.dockedEnabled) {
            return { false, ShipRejectReason::kDisabled };
        }
        if (!usesDoorTeleport && !isReturnCockpit) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }

        if (probe.spaceshipEditorOpen || probe.loadingMenuOpen ||
            probe.faderMenuOpen || probe.dialogueMenuOpen || probe.loadingScreenActive) {
            return { false, ShipRejectReason::kBlockingUiOpen };
        }

        if (probe.playerInSpaceCombat || probe.playerDead || probe.playerInDialogue) {
            return { false, ShipRejectReason::kPlayerBusyOrSpaceCombat };
        }

        if (usesDoorTeleport && (probe.doorBarred || probe.hasTransitionCell || probe.hasNativeNoFade)) {
            return { false, ShipRejectReason::kDoorLockedOrFlagged };
        }
        if (isReturnCockpit && !probe.hasTargetFurnHandle) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }
        if (!probe.sourceIsSpaceshipInterior || !probe.destIsSpaceshipInterior) {
            return { false, ShipRejectReason::kInvalidCellKind };
        }

        if (!LeadsToDockedShip(probe)) {
            return { false, ShipRejectReason::kDockedPartnerMismatch };
        }
        if (probe.shipDisabledOrDeleted || !probe.shipHas3D) {
            return { false, ShipRejectReason::kShipInvalidOrDisabled };
        }
        if (probe.shipLanded) {
            return { false, ShipRejectReason::kShipLanded };
        }
        if (!probe.shipInSpace) {
            return { false, ShipRejectReason::kShipNotInSpace };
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

    // The two ends of the ladder shaft of a landing bay
    inline constexpr std::uint32_t kFormIdOutsideHatch = 0x00144F86u;  // ShipExtDoor_ShipCeilingLoadHatch
    inline constexpr std::uint32_t kFormIdInsideHatch = 0x00144F85u;   // ShipFloorLoadHatch

    // The hatches between docked ships
    inline constexpr std::uint32_t kFormIdDockingHatchCeiling = 0x00009CF4u;  // ShipDockingHatchCeiling01
    inline constexpr std::uint32_t kFormIdDockingHatchFloor = 0x00205AA6u;    // ShipDockingHatchFloor

    [[nodiscard]] constexpr bool IsLandingHatch(std::uint32_t baseFormId) noexcept
    {
        return baseFormId == kFormIdOutsideHatch || baseFormId == kFormIdInsideHatch;
    }

    [[nodiscard]] constexpr bool IsLandingHatchPair(std::uint32_t baseFormIdA, std::uint32_t baseFormIdB) noexcept
    {
        return IsLandingHatch(baseFormIdA) && IsLandingHatch(baseFormIdB) && baseFormIdA != baseFormIdB;
    }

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
        { kFormIdInsideHatch, ShipDoorGeometryClass::kVerticalLadderHatch },
        { kFormIdOutsideHatch, ShipDoorGeometryClass::kVerticalLadderHatch },
        { kFormIdDockingHatchCeiling, ShipDoorGeometryClass::kVerticalLadderHatch },
        { kFormIdDockingHatchFloor, ShipDoorGeometryClass::kVerticalLadderHatch },
        { 0x00051CE8u, ShipDoorGeometryClass::kVerticalLadderHatch },          // ShipLDDoorFloor01
        { 0x0000B7D3u, ShipDoorGeometryClass::kVerticalLadderHatch },          // ShipLDMidSock1
        { 0x00010064u, ShipDoorGeometryClass::kVerticalLadderHatch },          // ShipRotoLiftDoor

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
        kPlayerInCombat,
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
        case ShipWalkThroughRejectReason::kPlayerInCombat:
            return "PlayerInCombat";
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
        bool                    playerInCombat{ false };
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

    // Whether a landed ship's door can be held open for the player to go through on foot. That is through the doorway of a
    // walk-in bay or up and down the ladder of the others.
    [[nodiscard]] constexpr ShipWalkThroughEligibilityResult EvaluateShipWalkThroughEligibility(
        const ShipWalkThroughEligibilityInput& input,
        const ShipTransitionConfig&            cfg) noexcept
    {
        // Docked airlocks and hatches have no corridor that lines up with the other side, so they always stay instant.
        if (!input.pluginEnabled || !IsLandedDoorDirection(input.direction)) {
            return { false, ShipWalkThroughRejectReason::kDisabledByConfig };
        }
        const bool isLadder = IsLandingHatchPair(input.doorABaseFormId, input.doorBBaseFormId);
        if (!(isLadder ? cfg.ladderHatchClimb : cfg.horizontalBayWalkThrough)) {
            return { false, ShipWalkThroughRejectReason::kDisabledByConfig };
        }
        if (!input.baseShipEligible) {
            return { false, ShipWalkThroughRejectReason::kBaseShipTransitionIneligible };
        }
        // Shots and blows do not carry over to the other side, so nobody should fight across an open bay. The door takes the
        // player through at once instead. A bay that is already open stays open, because this is only asked when a door opens.
        if (input.playerInCombat) {
            return { false, ShipWalkThroughRejectReason::kPlayerInCombat };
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

        if (!isLadder && !IsOpenableHorizontalShipDoor(input.doorABaseFormId)) {
            return { false, rejectClass(clsA) };
        }
        if (input.doorBBaseFormId == 0u) {
            return { false, ShipWalkThroughRejectReason::kUnknownOrUnsupportedDoorGeometry };
        }
        if (!isLadder && !IsOpenableHorizontalShipDoor(input.doorBBaseFormId)) {
            return { false,
                (clsB == ShipDoorGeometryClass::kVerticalLadderHatch ||
                 clsB == ShipDoorGeometryClass::kStaticPlugDockingDoor ||
                 clsB == ShipDoorGeometryClass::kStarbornSpecial)
                    ? ShipWalkThroughRejectReason::kAsymmetricPartnerDoor
                    : ShipWalkThroughRejectReason::kUnknownOrUnsupportedDoorGeometry };
        }

        if (input.direction == ShipTransitionDirection::kBoardDoor && !input.shipSubSceneAlreadyMounted &&
            input.availPhysMB < kPreMountMinFreeMB) {
            return { false, ShipWalkThroughRejectReason::kLowMemoryForShipPreMount };
        }

        return { true, ShipWalkThroughRejectReason::kEligible };
    }

    enum class DoorUse : std::uint8_t
    {
        kActivate,    // the door has started opening
        kHandleOpen,  // the game asks to move the player, sometimes without an opening animation
        kCrossing     // the player has already walked or climbed through
    };

    enum class BayHoldResult : std::uint8_t
    {
        kNotApplicable,
        kHeld,
        kPassAtOnce
    };

    // Ordinary activation waits for HandleOpen. A bay that nobody can walk through needs the same immediate, closed-door
    // passage whichever callback first sees it. An existing crossing must never start a second hold.
    template <class TryHold, class ShutDoor>
    [[nodiscard]] bool PrepareDoorTransition(DoorUse use, TryHold tryHold, ShutDoor shutDoor)
    {
        if (use == DoorUse::kCrossing) {
            return true;
        }
        const auto hold = tryHold();
        if (hold == BayHoldResult::kPassAtOnce) {
            shutDoor();
            return true;
        }
        return hold == BayHoldResult::kNotApplicable && use == DoorUse::kHandleOpen;
    }

    enum class HorizontalBayHullKind : std::uint8_t
    {
        // Not in the table. Many modded bays have a wall right behind the door: skip walk-through and stay instant.
        kUnknown = 0,
        // Solid outer shell backwall only (single-sided outward, separate interior floor): suppress collision while
        // open and hide visually when viewed from the cabin side.
        kUncutOuterShell,
        // Doorway is open in visuals and collision.
        kOpenDoorway,
        // Solid interior backwall and floor-coupled collision right behind the door: skip walk-through and stay instant.
        kUncutInteriorWall
    };

    [[nodiscard]] constexpr bool CanWalkThroughBay(HorizontalBayHullKind kind) noexcept
    {
        return kind == HorizontalBayHullKind::kUncutOuterShell || kind == HorizontalBayHullKind::kOpenDoorway;
    }

    enum class BayHullFormKind : std::uint8_t
    {
        kMovableStatic = 0,
        kStatic
    };

    struct HorizontalBayHullSpec
    {
        std::string_view      plugin{};  // empty for Starfield.esm
        std::uint32_t         localFormId{ 0u };
        BayHullFormKind       formKind{ BayHullFormKind::kMovableStatic };
        HorizontalBayHullKind kind{ HorizontalBayHullKind::kUnknown };
        float                 halfExtentMeters{ 0.0f };  // bay origin to snap seam along outward doorway normal
        float                 minDoorDeltaZ{ -2.5f };
        float                 maxDoorDeltaZ{ 2.5f };
    };

    // Every horizontal landing bay whose doorway has been checked. Only these can be held open.
    inline constexpr auto kHorizontalBayHulls = std::to_array<HorizontalBayHullSpec>({
        { "", 0x00224812u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 4.0f },      // SMOD_Bay_Taiyo_ShipBed-200_Fore
        { "", 0x00224808u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 4.0f },      // SMOD_Bay_Taiyo_ShipBed-200_Aft
        { "", 0x001A1D8Eu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutOuterShell, 4.0f },  // SMOD_Bay_Stroud_StabilityPro_Stbd
        { "", 0x001A1D8Fu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutOuterShell, 4.0f },  // SMOD_Bay_Stroud_StabilityPro_Port
        // Stroud Premium Edition: 134LSE Landing Bay A Fore/Aft (the game's uncut Deimos 120LD interior is right behind the door)
        { "stroudpremiumedition.esm", 0x3BB9u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutInteriorWall, 8.0f },
        { "stroudpremiumedition.esm", 0x0B51u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutInteriorWall, 8.0f },
        // Matilija Aerospace: Ship Bed LB500 Fore/Aft and MT54 (open like the Taiyo bay they are made from)
        { "MatilijasAerospace.esm", 0x1C4Cu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 4.0f },
        { "MatilijasAerospace.esm", 0x1C4Bu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 4.0f },
        { "MatilijasAerospace.esm", 0x0882u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 4.0f },
        // Matilija Aerospace: Hangar RVB1000 & LVB1000 (open dual doors at ±11.70..11.75 m, snap seams at ±12.0 m)
        { "MatilijasAerospace.esm", 0x2A5Cu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 12.0f, 0.0f, 7.0f },
        { "MatilijasAerospace.esm", 0x33B7u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 12.0f, 0.0f, 7.0f },
        // Va'ruun Technical Institute: Stability Pro Stbd/Port (copies of the Stroud shell with the doors in the same place)
        { "VaruunTechnicalInstituteShipHabs.esm", 0xAA8Du, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutOuterShell, 4.0f },
        { "VaruunTechnicalInstituteShipHabs.esm", 0xAA8Bu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutOuterShell, 4.0f },
        // DP Aerospace: Rev8 Hab (open doorway, door at -7.4 m, snap seam at -8.0 m)
        { "dpaerospace.esm", 0x368Au, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kOpenDoorway, 8.0f },
        // Matilija Aerospace: Ship Bed LB750 & CLB30 (reuse uncut Deimos 120LD interior backwall + floor-coupled collision)
        { "MatilijasAerospace.esm", 0x20EDu, BayHullFormKind::kStatic, HorizontalBayHullKind::kUncutInteriorWall, 8.0f },
        { "MatilijasAerospace.esm", 0x20EBu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutInteriorWall, 8.0f },
        { "MatilijasAerospace.esm", 0x20ECu, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutInteriorWall, 8.0f },
        { "MatilijasAerospace.esm", 0x0F53u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutInteriorWall, 8.0f },
        { "MatilijasAerospace.esm", 0x0F54u, BayHullFormKind::kMovableStatic, HorizontalBayHullKind::kUncutInteriorWall, 8.0f },
    });

    [[nodiscard]] constexpr bool ShouldDeferShipDetachOnExitReturn(
        const ShipTransitionConfig& cfg,
        bool                        pluginEnabled,
        bool                        isLandedShipWalkThroughExit,
        std::uint32_t               shipHandle) noexcept
    {
        return pluginEnabled && cfg.landedEnabled && isLandedShipWalkThroughExit && shipHandle != 0u;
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

    [[nodiscard]] constexpr bool IsLandedApproach(ShipApproachPreMountKind kind) noexcept
    {
        return kind == ShipApproachPreMountKind::kLandedVerticalBay ||
               kind == ShipApproachPreMountKind::kLandedHorizontalBay;
    }

    [[nodiscard]] constexpr bool IsApproachEnabled(ShipApproachPreMountKind kind, const ShipTransitionConfig& cfg) noexcept
    {
        switch (kind) {
        case ShipApproachPreMountKind::kNone:
            return false;
        case ShipApproachPreMountKind::kLandedVerticalBay:
            return cfg.landedEnabled;
        case ShipApproachPreMountKind::kLandedHorizontalBay:
            return cfg.landedEnabled && cfg.horizontalBayWalkThrough;
        case ShipApproachPreMountKind::kDockedBoardPartner:
        case ShipApproachPreMountKind::kDockedReturnHome:
            return cfg.dockedEnabled;
        }
        return false;
    }

    // Whether that ship is loaded before anybody uses its door, and stays for a moment after the door has shut. In performance
    // mode the player's own landed ship does neither. Docked ships are the same either way.
    [[nodiscard]] constexpr bool LoadsShipAhead(ShipApproachPreMountKind kind, const ShipTransitionConfig& cfg) noexcept
    {
        return IsApproachEnabled(kind, cfg) && !(cfg.performanceMode && IsLandedApproach(kind));
    }

    // A ship that takes longer to load counts as one that never will. The largest that the ship builder allows took 3.7 s on a
    // fast PC, and one took over 4 s on a PC that was busy with something else.
    inline constexpr double kMaxMountWaitMs = 15000.0;

    // For a door that opens once the ship behind it has loaded, so that nobody sees into nothing. Nothing tells when a load has
    // failed, and that must not lock the player out. So in the end the door opens all the same.
    class ShipLoadWait
    {
    public:
        [[nodiscard]] constexpr bool IsOver(bool isShipLoaded, double dtMs) noexcept
        {
            m_waitedMs += dtMs;
            return isShipLoaded || m_waitedMs >= kMaxMountWaitMs;
        }

    private:
        double m_waitedMs{ 0.0 };
    };

    // A door into a ship that has not loaded yet when the player uses that door. Their press counts once the ship is there.
    // From then on the ship belongs to the open door, or to the game while it moves the player. If neither has a use for it,
    // it goes again.
    class DelayedBoarding
    {
    public:
        struct Input
        {
            bool   isShipLoaded{ false };
            bool   isPlayerThere{ false };
            bool   isBayOpen{ false };
            double dtMs{ 0.0 };
        };

        enum class Action : std::uint8_t
        {
            kNone,
            kUseDoor,
            kLeaveShip,  // to the door that is open now
            kUnloadShip
        };

        [[nodiscard]] constexpr Action Update(const Input& input) noexcept
        {
            constexpr double kUnusedMs = 5000.0;  // a door that nobody can walk through takes a few seconds to open first
            if (m_isDoorUsed) {
                m_unusedMs += input.dtMs;
                return input.isBayOpen ? Action::kLeaveShip : m_unusedMs >= kUnusedMs ? Action::kUnloadShip : Action::kNone;
            }
            if (!input.isPlayerThere) {
                return Action::kUnloadShip;
            }
            m_isDoorUsed = m_load.IsOver(input.isShipLoaded, input.dtMs);
            return m_isDoorUsed ? Action::kUseDoor : Action::kNone;
        }

        [[nodiscard]] constexpr bool IsWaiting() const noexcept { return !m_isDoorUsed; }

    private:
        ShipLoadWait m_load{};
        bool         m_isDoorUsed{ false };
        double       m_unusedMs{ 0.0 };
    };

    // For a door that leads into the player's own landed ship. The Starborn ship's and any that is not in the list, as mods
    // add them, count as a hatch: the player crosses at once there too, so nothing has to be known about their shape.
    [[nodiscard]] constexpr ShipApproachPreMountKind LandedApproachKindOf(std::uint32_t baseFormId) noexcept
    {
        switch (ClassifyShipDoorGeometry(baseFormId)) {
        case ShipDoorGeometryClass::kHorizontalLandingBay:
        case ShipDoorGeometryClass::kHorizontalOpenableBulkhead:
            return ShipApproachPreMountKind::kLandedHorizontalBay;
        case ShipDoorGeometryClass::kVerticalLadderHatch:
        case ShipDoorGeometryClass::kStarbornSpecial:
        case ShipDoorGeometryClass::kUnknown:
            return ShipApproachPreMountKind::kLandedVerticalBay;
        case ShipDoorGeometryClass::kStaticPlugDockingDoor:
            return ShipApproachPreMountKind::kNone;
        }
        return ShipApproachPreMountKind::kNone;
    }

    enum class ShipApproachRejectReason : std::uint8_t
    {
        kEligible = 0,
        kPlayerBusy,
        kDoorLocked,
        kNotStarstation,
        kSceneWaitsInside,
        kOutOfTriggerRadius,
        kLowMemory,
        kAlreadyMounted
    };

    [[nodiscard]] constexpr std::string_view ToString(ShipApproachRejectReason reason) noexcept
    {
        switch (reason) {
        case ShipApproachRejectReason::kEligible:
            return "Eligible";
        case ShipApproachRejectReason::kPlayerBusy:
            return "PlayerBusy";
        case ShipApproachRejectReason::kDoorLocked:
            return "DoorLocked";
        case ShipApproachRejectReason::kNotStarstation:
            return "NotStarstation";
        case ShipApproachRejectReason::kSceneWaitsInside:
            return "SceneWaitsInside";
        case ShipApproachRejectReason::kOutOfTriggerRadius:
            return "OutOfTriggerRadius";
        case ShipApproachRejectReason::kLowMemory:
            return "LowMemory";
        case ShipApproachRejectReason::kAlreadyMounted:
            return "AlreadyMounted";
        }
        return "Unknown";
    }

    // The first visit to the Key opens with a killing in its hall. The scene starts when the hall loads, and the game skips
    // every part of it while the player is not there. So this hall, too, has to wait until the player goes through the door.
    [[nodiscard]] constexpr bool DoesSceneWaitInside(std::uint32_t cellFormId) noexcept
    {
        return cellFormId == 0x00234E05u;  // StationTheKeyShipInterior
    }

    // For a door that is known to lead into the ship, on a kind of approach that the settings allow.
    struct ShipApproachPreMountInput
    {
        ShipApproachPreMountKind kind{ ShipApproachPreMountKind::kNone };
        bool                     playerBusy{ false };
        bool                     doorBarred{ false };
        bool                     destIsStarstation{ false };
        std::uint32_t            destCellFormId{ 0 };
        bool                     destAlreadyMounted{ false };
        float                    distMeters{ 999.0f };
        std::uint64_t            availPhysMB{ 0 };
    };

    struct ShipApproachPreMountResult
    {
        bool                     eligible{ false };
        ShipApproachRejectReason reason{ ShipApproachRejectReason::kEligible };
        bool                     adopt{ false };  // already mounted with no owner: take it over instead of mounting
    };

    // False for a distance that is not a number, which a broken position leads to.
    [[nodiscard]] constexpr bool IsWithinMeters(float distMeters, float radiusMeters) noexcept
    {
        return distMeters >= 0.0f && distMeters <= radiusMeters;
    }

    [[nodiscard]] constexpr float ShipApproachRadius(ShipApproachPreMountKind kind) noexcept
    {
        if (kind == ShipApproachPreMountKind::kDockedBoardPartner) {
            return kDockedPartnerPreMountRadiusMeters;
        }
        return IsLandedApproach(kind) ? kLandedPreMountRadiusMeters : kDockedHomePreMountRadiusMeters;
    }

    [[nodiscard]] constexpr float EffectiveShipApproachCancelRadius(ShipApproachPreMountKind kind) noexcept
    {
        if (kind == ShipApproachPreMountKind::kDockedBoardPartner) {
            return kDockedPartnerCancelRadiusMeters;
        }
        return IsLandedApproach(kind) ? kLandedCancelRadiusMeters : kDockedHomeCancelRadiusMeters;
    }

    [[nodiscard]] constexpr ShipApproachPreMountResult EvaluateShipApproachPreMount(
        const ShipApproachPreMountInput& input) noexcept
    {
        if (input.playerBusy) {
            return { false, ShipApproachRejectReason::kPlayerBusy };
        }
        if (input.doorBarred) {
            return { false, ShipApproachRejectReason::kDoorLocked };
        }
        // To the quests for boarding a ship, its cockpit loading means that the player has come aboard: they sound the
        // alarm and send the crew after the player. So that has to wait until the player goes through the door.
        if (input.kind == ShipApproachPreMountKind::kDockedBoardPartner && !input.destIsStarstation) {
            return { false, ShipApproachRejectReason::kNotStarstation };
        }
        if (DoesSceneWaitInside(input.destCellFormId)) {
            return { false, ShipApproachRejectReason::kSceneWaitsInside };
        }
        // The engine mounts docked interiors itself, but never a landed ship's while the player is outside. One found
        // mounted there was left behind by an unload that came while it was still streaming in.
        if (input.destAlreadyMounted && !IsLandedApproach(input.kind)) {
            return { false, ShipApproachRejectReason::kAlreadyMounted };
        }

        if (!IsWithinMeters(input.distMeters, ShipApproachRadius(input.kind))) {
            return { false, ShipApproachRejectReason::kOutOfTriggerRadius };
        }
        if (input.destAlreadyMounted) {
            return { true, ShipApproachRejectReason::kEligible, true };
        }
        if (input.availPhysMB < kPreMountMinFreeMB) {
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
        float                       distMeters) noexcept
    {
        if (kind == ShipApproachPreMountKind::kNone ||
            !featureEnabled ||
            !stillValidState ||
            blockingUiOpen ||
            playerInSpaceCombat) {
            return true;
        }
        return !IsWithinMeters(distMeters, EffectiveShipApproachCancelRadius(kind));
    }

    // The engine ignores an unload while the interior is still streaming in, then mounts it with no owner. So an unload
    // waits for that to finish.
    [[nodiscard]] constexpr bool ShouldWaitForMountBeforeDetach(bool mounted, double msSinceMountRequest) noexcept
    {
        return !mounted && msSinceMountRequest < kMaxMountWaitMs;
    }

    // The game moves the player within a few frames of being asked to, unless it refuses.
    inline constexpr double kMaxMoveRequestAgeMs = 2500.0;

    [[nodiscard]] constexpr bool IsMoveRequestStale(double msSinceRequest) noexcept
    {
        return msSinceRequest > kMaxMoveRequestAgeMs;
    }

    // Pure policy for deferring bSaveOnTravel autosaves until an open bay doorway has cleared. Saving shuts the bay, so an
    // autosave that has waited long enough still waits for the player to leave the doorway.
    enum class DeferredTravelAutosaveAction : std::uint8_t
    {
        kWait = 0,
        kFlushNow
    };

    inline constexpr double kDeferredAutosaveGraceAfterClearMs = 600.0;
    inline constexpr double kDeferredAutosaveMaxHoldMs = 15000.0;

    [[nodiscard]] constexpr DeferredTravelAutosaveAction EvaluateDeferredTravelAutosave(
        bool   doorwayActive,
        bool   playerInDoorway,
        double msSinceDoorwayClear,
        double totalElapsedMs,
        bool   inMenuOrLoading,
        bool   playerDead) noexcept
    {
        if (inMenuOrLoading || playerDead) {
            return DeferredTravelAutosaveAction::kWait;
        }
        if (!doorwayActive && msSinceDoorwayClear >= kDeferredAutosaveGraceAfterClearMs) {
            return DeferredTravelAutosaveAction::kFlushNow;
        }
        if (totalElapsedMs >= kDeferredAutosaveMaxHoldMs && !playerInDoorway) {
            return DeferredTravelAutosaveAction::kFlushNow;
        }
        return DeferredTravelAutosaveAction::kWait;
    }

    // Protected by the controller's state mutex. Engine queries and the save request run outside it.
    struct DeferredTravelAutosaveState
    {
        bool   pending{ false };
        bool   flushingNow{ false };
        double armedAtMs{ 0.0 };
        double doorwayClearSinceMs{ 0.0 };

        constexpr void Arm(double nowMs) noexcept
        {
            *this = { .pending = true, .armedAtMs = nowMs };
        }

        [[nodiscard]] constexpr bool IsFlushDue(
            double nowMs, bool doorwayActive, bool playerInDoorway, bool inMenuOrLoading, bool playerDead) noexcept
        {
            if (!pending) {
                return false;
            }
            if (doorwayActive) {
                doorwayClearSinceMs = 0.0;
            } else if (doorwayClearSinceMs <= 0.0) {
                doorwayClearSinceMs = nowMs;
            }
            const double msSinceClear = doorwayClearSinceMs > 0.0 ? nowMs - doorwayClearSinceMs : 0.0;
            return EvaluateDeferredTravelAutosave(doorwayActive, playerInDoorway, msSinceClear, nowMs - armedAtMs,
                       inMenuOrLoading, playerDead) == DeferredTravelAutosaveAction::kFlushNow;
        }

        // Only once the game allows saving: it drops an autosave that it has to refuse, as during a conversation.
        [[nodiscard]] constexpr bool TryBeginFlush(bool isSavingAllowed) noexcept
        {
            // A load or reset can have cancelled the request in the meantime.
            if (!pending || !isSavingAllowed) {
                return false;
            }
            pending = false;
            flushingNow = true;
            return true;
        }
    };

    // Loaded ahead, a transition takes less than 30 ms. One that takes this long says why, in release builds too.
    inline constexpr double kSlowTransitionMs = 250.0;

    // What an exit does while the world outside is still loading.
    enum class ExitWaitAction : std::uint8_t
    {
        kArrive = 0,
        kWait,
        kUseGameWait
    };

    inline constexpr double kExitWaitForGroundMs = 250.0;

    // The player needs the ground nearby, and the world's persistent cell to be attached. That cell is still loading something
    // at every exit, but it can be anywhere in the world, so it comes in after the player arrived, as it does while walking.
    [[nodiscard]] constexpr ExitWaitAction EvaluateExitWait(
        bool groundLoaded, bool worldCellAttached, double waitedMs) noexcept
    {
        if (groundLoaded && worldCellAttached) {
            return ExitWaitAction::kArrive;
        }
        return waitedMs < kExitWaitForGroundMs ? ExitWaitAction::kWait : ExitWaitAction::kUseGameWait;
    }

    enum class BayDoorPress : std::uint8_t
    {
        kOtherDoor,
        kKeepOpen,
        kClose
    };

    // The two references trade places when the player crosses. During the move neither can be used.
    struct OpenBayDoors
    {
        enum class Phase : std::uint8_t
        {
            kBeforeCrossing,
            kCrossing,
            kAfterCrossing
        };

        std::uint32_t nearDoor{ 0 };
        std::uint32_t farDoor{ 0 };
        Phase         phase{ Phase::kBeforeCrossing };

        [[nodiscard]] constexpr bool Contains(std::uint32_t doorId) const noexcept
        {
            return doorId != 0u && (doorId == nearDoor || doorId == farDoor);
        }

        [[nodiscard]] constexpr bool HeldForOthers(std::uint32_t doorId) const noexcept
        {
            return phase != Phase::kCrossing && Contains(doorId);
        }

        [[nodiscard]] BayDoorPress PlayerPress(std::uint32_t doorId, const DoorwayFrame& frame, Vec3 playerPos) const noexcept
        {
            if (!Contains(doorId)) {
                return BayDoorPress::kOtherDoor;
            }
            // The far door belongs to another cell. Letting the game activate it can start a second trip.
            if (phase == Phase::kCrossing || doorId == farDoor || !frame.valid || IsInBayDoorway(frame, playerPos)) {
                return BayDoorPress::kKeepOpen;
            }
            return BayDoorPress::kClose;
        }
    };

    // Whether the game can move somebody other than the player through one of these doors. Companions cross with the player,
    // so they must not come a second time. Those who were left behind can still follow through the far side.
    [[nodiscard]] constexpr bool CanOthersPassOpenBay(
        const OpenBayDoors& doors, std::uint32_t doorId, bool isActor, bool isCompanion) noexcept
    {
        return (doors.phase == OpenBayDoors::Phase::kAfterCrossing && doorId == doors.farDoor) || (isActor && !isCompanion);
    }

    // Where someone who follows the player is.
    struct FollowerPlace
    {
        bool  isAcross{ false };  // on the other side of a doorway, or anywhere else but in the same cell or outdoors
        float metersFromPlayer{ 0.0f };
    };

    // When the player has just gone through a doorway. The others come along on foot.
    [[nodiscard]] constexpr bool IsLeftBehind(const FollowerPlace& place) noexcept
    {
        constexpr float kWalksUpMeters = 50.0f;
        return place.isAcross || place.metersFromPlayer > kWalksUpMeters;
    }

    // Moments later. Someone may have come by another door, or a quest may have moved them to where it needs them.
    [[nodiscard]] constexpr bool HasStillToCome(const FollowerPlace& whenLeftBehind, const FollowerPlace& now) noexcept
    {
        return whenLeftBehind.isAcross ? now.isAcross : IsLeftBehind(now);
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
