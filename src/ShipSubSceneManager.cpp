#include "ShipSubSceneManager.h"

#include "Config.h"
#include "DockedAirlock.h"
#include "ShipTransitionController.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace OSF::Seamless
{
    namespace
    {
        void ProbeExteriorGridForExit(
            RE::TESWorldSpace*  targetWs,
            const RE::NiPoint3& targetPos,
            bool&               outDestGridAttached,
            bool&               outCenterMatches) noexcept
        {
            outDestGridAttached = false;
            outCenterMatches = false;

            const auto* tes = RE::TES::GetSingleton();
            if (!tes || !targetWs || tes->worldSpace != targetWs) {
                return;
            }
            if (!std::isfinite(targetPos.x) || !std::isfinite(targetPos.y)) {
                return;
            }

            std::int32_t gx = 0;
            std::int32_t gy = 0;
            Engine::ComputeExteriorGridCoords(targetWs, targetPos, gx, gy);

            const auto   tesAddr = reinterpret_cast<std::uintptr_t>(tes);
            std::int32_t savedX = 0x7FFFFFFF;
            std::int32_t savedY = 0x7FFFFFFF;
            std::int32_t gridCenterX = 0x7FFFFFFF;
            std::int32_t gridCenterY = 0x7FFFFFFF;
            if (Engine::ProbeReadable(tesAddr + 0x130u, 8u)) {
                std::memcpy(&savedX, reinterpret_cast<const void*>(tesAddr + 0x130u), sizeof(savedX));
                std::memcpy(&savedY, reinterpret_cast<const void*>(tesAddr + 0x134u), sizeof(savedY));
            }
            if (Engine::ProbeReadable(tesAddr + 0x20u, 8u)) {
                std::memcpy(&gridCenterX, reinterpret_cast<const void*>(tesAddr + 0x20u), sizeof(gridCenterX));
                std::memcpy(&gridCenterY, reinterpret_cast<const void*>(tesAddr + 0x24u), sizeof(gridCenterY));
            }

            const std::int32_t refCenterX = (savedX != 0x7FFFFFFF) ? savedX : gridCenterX;
            const std::int32_t refCenterY = (savedY != 0x7FFFFFFF) ? savedY : gridCenterY;
            // Allow +/-1 grid cell delta (well within the attached exterior grid) so large ships straddling
            // a 100 m cell boundary can exit seamlessly as long as outDestGridAttached confirms (gx, gy) is live.
            outCenterMatches =
                (refCenterX != 0x7FFFFFFF && refCenterY != 0x7FFFFFFF &&
                 gridCenterX != 0x7FFFFFFF && gridCenterY != 0x7FFFFFFF &&
                 std::abs(refCenterX - gx) <= 1 && std::abs(refCenterY - gy) <= 1 &&
                 std::abs(gridCenterX - gx) <= 1 && std::abs(gridCenterY - gy) <= 1);

            outDestGridAttached = Engine::IsGridCellAttached(targetWs, gx, gy);
        }

        [[nodiscard]] std::string ManagedModeName(
            ShipSubSceneManager::ManagedSubSceneMode mode,
            ShipApproachPreMountKind                 approachKind)
        {
            switch (mode) {
            case ShipSubSceneManager::ManagedSubSceneMode::kNone:
                return "None";
            case ShipSubSceneManager::ManagedSubSceneMode::kPreMountedForBoard:
                return "PreMountedForBoard";
            case ShipSubSceneManager::ManagedSubSceneMode::kRetainedForReturnBay:
                return "RetainedForReturnBay";
            case ShipSubSceneManager::ManagedSubSceneMode::kApproach:
                return std::string{ "Approach" }.append(ToString(approachKind));
            }
            return "Unknown";
        }
    }

    ShipSubSceneManager& ShipSubSceneManager::GetSingleton()
    {
        static ShipSubSceneManager instance;
        return instance;
    }

    ShipSubSceneManager::LiveLandedProbeContext ShipSubSceneManager::EvaluateLiveLandedProbe(
        ShipTransitionDirection            direction,
        RE::PlayerCharacter*               player,
        const Engine::DoorInfo*            doorInfo,
        const Engine::TeleportRequestView* directReq) const
    {
        LiveLandedProbeContext ctx{};
        const auto             cfg = ConfigManager::GetSingleton().Get();

        LandedShipProbe probe{};
        probe.direction = direction;

        probe.spaceshipEditorOpen = Engine::IsMenuOpen(Engine::Menu::kSpaceshipEditor);
        probe.loadingMenuOpen = Engine::IsMenuOpen(Engine::Menu::kLoading);
        probe.faderMenuOpen = Engine::IsMenuOpen(Engine::Menu::kFader);
        probe.dialogueMenuOpen = Engine::IsMenuOpen(Engine::Menu::kDialogue);
        probe.loadingScreenActive = (Engine::ReadGlobalLoadingScreenActive() != 0u);

        probe.playerInSpaceCombat = Engine::IsPlayerInSpaceCombatSafe();
        probe.playerDead = player ? player->IsDead() : true;
        probe.playerInDialogue = Engine::IsPlayerInDialogue();

        const auto* playerCell = player ? player->parentCell : nullptr;
        const auto  playerCellKind = Engine::ClassifyInteriorCell(playerCell);
        probe.playerInExterior = (playerCellKind == InteriorCellKind::kNotInterior);
        probe.playerInSpaceshipInterior = (playerCellKind == InteriorCellKind::kSpaceshipInterior);

        if (doorInfo) {
            probe.doorBarred = doorInfo->isBarred;
            probe.hasTransitionCell = (doorInfo->transitionCell != nullptr);
            probe.hasNativeNoFade = doorInfo->skipsLoadScreen;
            probe.destIsSpaceshipInterior = (!doorInfo->isExteriorDest && doorInfo->destCellKind == InteriorCellKind::kSpaceshipInterior);
            probe.linkedDoorInSpaceshipExterior =
                (doorInfo->destCellKind == InteriorCellKind::kSpaceshipExterior) ||
                (doorInfo->destCellKind == InteriorCellKind::kNotInterior && doorInfo->destWorldSpace != nullptr) ||
                (doorInfo->linkedDoorParentCell != nullptr && Engine::IsCellSpaceshipExterior(doorInfo->linkedDoorParentCell));
        } else if (directReq) {
            probe.hasTargetFurnHandle = (directReq->targetFurnHandle != 0u);
            probe.destIsSpaceshipInterior =
                (directReq->interiorCell != nullptr &&
                 Engine::ClassifyInteriorCell(directReq->interiorCell) == InteriorCellKind::kSpaceshipInterior);
        }

        const RE::TESObjectCELL* shipInteriorCell = nullptr;
        if (direction == ShipTransitionDirection::kBoardDoor || direction == ShipTransitionDirection::kBoardCockpit) {
            shipInteriorCell = doorInfo ? doorInfo->destCell : (directReq ? directReq->interiorCell : nullptr);
        } else {
            shipInteriorCell = playerCell;
        }
        ctx.shipCellFormId = shipInteriorCell ? shipInteriorCell->GetFormID() : 0u;

        RE::NiPointer<RE::TESObjectREFR> shipRefStrong;
        RE::TESObjectREFR*               shipRef = nullptr;
        std::uint32_t                    shipHandle = 0u;
        if (shipInteriorCell) {
            shipHandle = Engine::LookupSpaceshipHandleByCellPtr(shipInteriorCell);
            if (shipHandle != 0u) {
                shipRefStrong = Engine::ResolveLinkedDoor(shipHandle);
                shipRef = shipRefStrong.get();
            }
        }
        if (!shipRef && player &&
            (direction == ShipTransitionDirection::kExitDoor || direction == ShipTransitionDirection::kExitCockpit)) {
            shipRef = player->GetSpaceship(true);
        }
        ctx.shipHandle = shipHandle;

        RE::TESWorldSpace* shipWs = nullptr;

        probe.shipRefValid = (shipRef != nullptr &&
                              Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(shipRef), sizeof(RE::TESObjectREFR)));
        if (probe.shipRefValid) {
            ctx.shipFormId = shipRef->GetFormID();
            probe.shipDisabledOrDeleted = (shipRef->IsDisabled() || shipRef->IsDeleted());
            probe.shipHas3D = static_cast<bool>(shipRef->Get3D(false));
            probe.shipInSpace = shipRef->IsInSpace(true);
            probe.shipDocked = shipRef->IsSpaceshipDocked();
            probe.shipIsLanded = shipRef->IsSpaceshipLanded();
            probe.shipIsInExterior = (shipInteriorCell != nullptr) && Engine::IsShipInExteriorByCell(shipInteriorCell);

            const auto* shipParentCell = shipRef->parentCell;
            probe.shipParentCellExteriorAttached =
                (shipParentCell != nullptr &&
                 Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(shipParentCell), sizeof(RE::TESObjectCELL)) &&
                 !shipParentCell->IsInterior() &&
                 shipParentCell->IsAttached());

            shipWs = shipRef->GetParentWorldSpace();
            probe.shipWorldSpaceFormId = shipWs ? shipWs->GetFormID() : 0u;
        }

        const auto* tes = RE::TES::GetSingleton();
        probe.tesWorldSpaceFormId = (tes && tes->worldSpace) ? tes->worldSpace->GetFormID() : 0u;

        if (IsLandedExitDirection(direction)) {
            RE::TESWorldSpace* targetWs = shipWs;
            RE::NiPoint3       targetPos{};
            if (direction == ShipTransitionDirection::kExitCockpit && directReq) {
                if (directReq->worldSpace) {
                    targetWs = directReq->worldSpace;
                }
                targetPos = directReq->position;
            } else if (probe.shipRefValid) {
                if (doorInfo && doorInfo->destCellKind == InteriorCellKind::kNotInterior && doorInfo->destWorldSpace != nullptr) {
                    targetWs = doorInfo->destWorldSpace;
                    targetPos = doorInfo->destPos;
                } else {
                    targetPos = doorInfo ? Engine::ShipPointToWorld(*shipRef, doorInfo->destPos) : shipRef->GetPosition();
                }
            }
            ctx.resolvedWs = targetWs;
            ProbeExteriorGridForExit(targetWs, targetPos, probe.destGridCellAttached, probe.tesExteriorCenterMatches);
        }

        if (!cfg.enabled) {
            ctx.result = { false, ShipRejectReason::kDisabled };
        } else {
            ctx.result = EvaluateLandedShipEligibility(probe, cfg.ship);
        }
        return ctx;
    }

    ShipSubSceneManager::LiveDockedProbeContext ShipSubSceneManager::EvaluateLiveDockedProbe(
        ShipTransitionDirection            direction,
        RE::PlayerCharacter*               player,
        const Engine::DoorInfo*            doorInfo,
        const Engine::TeleportRequestView* directReq) const
    {
        LiveDockedProbeContext ctx{};
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope dockedTime{ Bench::Kind::kDockedProbe };
#endif
        const auto             cfg = ConfigManager::GetSingleton().Get();

        DockedShipProbe probe{};

        probe.spaceshipEditorOpen = Engine::IsMenuOpen(Engine::Menu::kSpaceshipEditor);
        probe.loadingMenuOpen = Engine::IsMenuOpen(Engine::Menu::kLoading);
        probe.faderMenuOpen = Engine::IsMenuOpen(Engine::Menu::kFader);
        probe.dialogueMenuOpen = Engine::IsMenuOpen(Engine::Menu::kDialogue);
        probe.loadingScreenActive = (Engine::ReadGlobalLoadingScreenActive() != 0u);

        probe.playerInSpaceCombat = Engine::IsPlayerInSpaceCombatSafe();
        probe.playerDead = player ? player->IsDead() : true;
        probe.playerInDialogue = Engine::IsPlayerInDialogue();

        const auto* sourceCell = player ? player->parentCell : nullptr;
        const auto* destCell = doorInfo ? doorInfo->destCell : (directReq ? directReq->interiorCell : nullptr);
        probe.sourceIsSpaceshipInterior = (Engine::ClassifyInteriorCell(sourceCell) == InteriorCellKind::kSpaceshipInterior);
        probe.destIsSpaceshipInterior = (Engine::ClassifyInteriorCell(destCell) == InteriorCellKind::kSpaceshipInterior);

        ctx.destCellFormId = destCell ? destCell->GetFormID() : 0u;

        if (doorInfo) {
            probe.doorBarred = doorInfo->isBarred;
            probe.hasTransitionCell = (doorInfo->transitionCell != nullptr);
            probe.hasNativeNoFade = doorInfo->skipsLoadScreen;
        }
        if (directReq) {
            probe.hasTargetFurnHandle = (directReq->targetFurnHandle != 0u);
        }

        const auto homeShip = Engine::GetPlayerHomeShipSafe(player);
        const auto sourceShip = Engine::GetShipOfCell(sourceCell);
        const auto destShip = Engine::GetShipOfCell(destCell);
        const auto formIdOf = [](const RE::TESObjectREFR* ref) { return ref ? ref->GetFormID() : 0u; };

        // A door can lead either way. Use the same live owners for direction and eligibility.
        ctx.direction = ResolveDockedDirection(direction, homeShip && destShip == homeShip);
        probe.direction = ctx.direction;
        probe.sourceShipFormId = formIdOf(sourceShip.get());
        probe.destShipFormId = formIdOf(destShip.get());
        probe.sourceDockedToFormId = formIdOf(Engine::GetDockedPartnerShipRef(sourceShip.get()));
        if (!LeadsToDockedShip(probe)) {
            probe.destDockedToFormId = formIdOf(Engine::GetDockedPartnerShipRef(destShip.get()));
        }

        ctx.homeShipFormId = formIdOf(homeShip.get());
        ctx.destShipFormId = probe.destShipFormId;

        // Two docked ships are in the same space cell, so one of them is enough to check. That is the player's own if it can be,
        // because it is not known whether every starstation has 3D of its own.
        if (const auto& ship = (destShip == homeShip) ? destShip : sourceShip; ship) {
            probe.shipDisabledOrDeleted = (ship->IsDisabled() || ship->IsDeleted());
            probe.shipHas3D = static_cast<bool>(ship->Get3D(false));
            probe.shipLanded = ship->IsSpaceshipLanded();
            probe.shipInSpace = ship->IsInSpace(true);
        }

        if (!cfg.enabled) {
            ctx.result = { false, ShipRejectReason::kDisabled };
        } else {
            ctx.result = EvaluateDockedShipEligibility(probe, cfg.ship);
        }
        return ctx;
    }

    ShipSubSceneManager::ShipDoorEvaluation ShipSubSceneManager::EvaluateDoorTransition(
        const Engine::DoorInfo& info,
        RE::PlayerCharacter*    player) const
    {
        ShipDoorEvaluation out{};
        if (!player || !player->parentCell) {
            return out;
        }
        const auto playerKind = Engine::ClassifyInteriorCell(player->parentCell);

        // Case 1: Landed ship BoardDoor (Exterior -> SpaceshipInterior)
        if (playerKind == InteriorCellKind::kNotInterior &&
            !info.isExteriorDest &&
            info.destCellKind == InteriorCellKind::kSpaceshipInterior) {
            out.isShipCandidate = true;
            out.direction = ShipTransitionDirection::kBoardDoor;
            const auto ctx = EvaluateLiveLandedProbe(out.direction, player, &info, nullptr);
            out.eligible = ctx.result.eligible;
            out.rejectReason = ctx.result.reason;
            out.shipHandle = ctx.shipHandle;
            out.shipFormId = ctx.shipFormId;
            return out;
        }

        // Case 2: Landed ship ExitDoor (SpaceshipInterior -> Exterior / SpaceshipExterior)
        if (playerKind == InteriorCellKind::kSpaceshipInterior && info.isExteriorDest) {
            out.isShipCandidate = true;
            out.direction = ShipTransitionDirection::kExitDoor;
            const auto ctx = EvaluateLiveLandedProbe(out.direction, player, &info, nullptr);
            out.eligible = ctx.result.eligible;
            out.rejectReason = ctx.result.reason;
            out.shipHandle = ctx.shipHandle;
            out.shipFormId = ctx.shipFormId;
            out.resolvedWs = ctx.resolvedWs;
            return out;
        }

        // Case 3: From a ship or starstation into the one it is docked to. A station's own doors and airlocks to a
        // kSpaceshipDungeon come through here as well and are refused, which leaves them to the game.
        if (!info.isExteriorDest &&
            (playerKind == InteriorCellKind::kSpaceshipInterior || info.destCellKind == InteriorCellKind::kSpaceshipInterior)) {
            out.isShipCandidate = true;
            out.isDocked = true;
            const auto ctx = EvaluateLiveDockedProbe(ShipTransitionDirection::kDockedBoardDoor, player, &info, nullptr);
            out.direction = ctx.direction;
            out.eligible = ctx.result.eligible;
            out.rejectReason = ctx.result.reason;
            return out;
        }

        return out;
    }

    ShipSubSceneManager::ShipWalkThroughContext ShipSubSceneManager::EvaluateWalkThroughForDoor(
        const Engine::DoorInfo& info,
        RE::PlayerCharacter*    player) const
    {
        ShipWalkThroughContext out{};
        const auto             cfg = ConfigManager::GetSingleton().Get();
        const auto             doorEval = EvaluateDoorTransition(info, player);
        if (!doorEval.isShipCandidate || doorEval.isDocked) {
            out.rejectReason = ShipWalkThroughRejectReason::kBaseShipTransitionIneligible;
            return out;
        }

        const bool isBoard = (doorEval.direction == ShipTransitionDirection::kBoardDoor);
        out.isBoard = isBoard;
        out.shipHandle = doorEval.shipHandle;
        out.shipFormId = doorEval.shipFormId;
        out.resolvedWs = doorEval.resolvedWs;

        std::uint32_t linkedDoorBaseFormId = 0u;
        if (const auto linkedRef = Engine::ResolveLinkedDoor(info.linkedDoorHandle); linkedRef) {
            if (const auto base = linkedRef->GetBaseObject(); base) {
                linkedDoorBaseFormId = base->GetFormID();
            }
        }

        const bool subMounted =
            isBoard && info.destCell != nullptr && Engine::CellHasMountedSubScene(info.destCell);

        ShipWalkThroughEligibilityInput wtIn{};
        wtIn.direction = doorEval.direction;
        wtIn.pluginEnabled = cfg.enabled;
        wtIn.baseShipEligible = doorEval.eligible;
        wtIn.playerInCombat = Engine::IsPlayerInCombat(player);
        wtIn.shipSubSceneAlreadyMounted = subMounted;
        wtIn.doorABaseFormId = info.baseFormId;
        wtIn.doorBBaseFormId = linkedDoorBaseFormId;
        wtIn.availPhysMB = Engine::QueryAvailablePhysicalMemoryMB();

        const auto wtRes = EvaluateShipWalkThroughEligibility(wtIn, cfg.ship);
        out.eligible = wtRes.eligible;
        out.rejectReason = wtRes.reason;
        return out;
    }

    bool ShipSubSceneManager::PromoteOrPreMountForBayHold(
        std::uint32_t      shipHandle,
        std::uint32_t      shipFormId,
        RE::TESObjectCELL* shipInteriorCell)
    {
        if (shipHandle == 0u || !shipInteriorCell) {
            return false;
        }

        const std::uint32_t      cellId = shipInteriorCell->GetFormID();
        std::uint32_t            existingHandle = 0u;
        ManagedSubSceneMode      prevMode = ManagedSubSceneMode::kNone;
        ShipApproachPreMountKind prevKind = ShipApproachPreMountKind::kNone;
        bool                     approachPending = false;
        {
            std::scoped_lock lock{ m_managedMutex };
            existingHandle = m_managedShipHandle;
            prevMode = m_managedMode;
            prevKind = m_managedApproachKind;
            // A fast approach can reach the door while the original attach is still streaming.
            approachPending = prevMode == ManagedSubSceneMode::kApproach && IsLandedApproach(prevKind) &&
                              existingHandle == shipHandle && m_managedShipCellFormId == cellId &&
                              Engine::NowMs() - m_managedMountedMs < kMaxMountWaitMs;
        }
        if (existingHandle != 0u && existingHandle != shipHandle) {
            (void)DetachManagedSubSceneIfNeeded("superseded by another ship bay");
            prevMode = ManagedSubSceneMode::kNone;
        }

        const auto manageForBoard = [&] {
            std::scoped_lock lock{ m_managedMutex };
            m_managedMode = ManagedSubSceneMode::kPreMountedForBoard;
            m_managedApproachKind = ShipApproachPreMountKind::kNone;
            m_managedShipHandle = shipHandle;
            m_managedShipFormId = shipFormId;
            m_managedShipCellFormId = cellId;
            m_managedApproachDoorFormId = 0u;
            m_managedMountedMs = Engine::NowMs();
        };

        if (approachPending || Engine::CellHasMountedSubScene(shipInteriorCell)) {
            // The game does not mount a landed ship while the player is outside, so one without an owner is taken over.
            (void)TakeBackPendingUnload(cellId);
            manageForBoard();
            if (prevMode != ManagedSubSceneMode::kNone && prevMode != ManagedSubSceneMode::kPreMountedForBoard) {
                REX::DEBUG("[Ship] Bay PROMOTE_PREMOUNT prevMode={} ship=0x{:08X} cell=0x{:08X}",
                    ManagedModeName(prevMode, prevKind), shipFormId, cellId);
            } else {
                REX::DEBUG("[Ship] Bay PREMOUNT_REUSE ship=0x{:08X} cell=0x{:08X}", shipFormId, cellId);
            }
            return true;
        }

        const std::uint64_t availMB = Engine::QueryAvailablePhysicalMemoryMB();
        if (availMB < kPreMountMinFreeMB) {
            REX::INFO("[Ship] Bay PREMOUNT_SKIP_RAM ship=0x{:08X} freeMB={} < minMB={}", shipFormId, availMB, kPreMountMinFreeMB);
            return false;
        }

        auto shipStrong = Engine::ResolveLinkedDoor(shipHandle);
        if (!shipStrong || shipStrong->IsDisabled() || shipStrong->IsDeleted() ||
            !static_cast<bool>(shipStrong->Get3D(false)) ||
            !shipStrong->IsSpaceshipLanded() ||
            shipStrong->IsSpaceshipDocked() ||
            shipStrong->IsInSpace(true)) {
            return false;
        }

        const double t0 = Engine::NowMs();
        if (!TakeBackPendingUnload(cellId) && !Engine::AttachSpaceshipInteriorCell(shipStrong.get())) {
            return false;
        }
        const double attachMs = Engine::NowMs() - t0;
        const bool   mountedNow = Engine::CellHasMountedSubScene(shipInteriorCell);
        manageForBoard();
        REX::DEBUG("[Ship] Bay PREMOUNT_OK ship=0x{:08X} cell=0x{:08X} attachMs={:.2f} mountedNow={} freeMB={}",
            shipFormId, cellId, attachMs, mountedNow, availMB);
        return true;
    }

    bool ShipSubSceneManager::DemoteToApproachOrDetach(
        std::uint32_t doorFormId,
        const char*   reason,
        bool          allowDemote)
    {
        std::uint32_t       curHandle = 0u;
        std::uint32_t       curShipId = 0u;
        std::uint32_t       curCellId = 0u;
        ManagedSubSceneMode curMode = ManagedSubSceneMode::kNone;
        {
            std::scoped_lock lock{ m_managedMutex };
            curHandle = m_managedShipHandle;
            curShipId = m_managedShipFormId;
            curCellId = m_managedShipCellFormId;
            curMode = m_managedMode;
        }
        if (curHandle == 0u) {
            std::scoped_lock lock{ m_managedMutex };
            ClearDeferExitTrackingLocked();
            return false;
        }

        const bool modeEligible =
            (curMode == ManagedSubSceneMode::kPreMountedForBoard ||
             curMode == ManagedSubSceneMode::kRetainedForReturnBay);

        if (allowDemote && doorFormId != 0u && modeEligible) {
            const auto  cfg = ConfigManager::GetSingleton().Get();
            auto* const main = RE::Main::GetSingleton();
            auto* const player = RE::PlayerCharacter::GetSingleton();

            const bool blockingUi =
                !main || main->quitGame || main->resetGame || main->isGameMenuPaused ||
                Engine::ReadGlobalLoadingScreenActive() != 0u ||
                Engine::IsMenuOpen(Engine::Menu::kSpaceshipEditor) ||
                Engine::IsMenuOpen(Engine::Menu::kLoading) ||
                Engine::IsMenuOpen(Engine::Menu::kFader) ||
                Engine::IsMenuOpen(Engine::Menu::kDialogue) ||
                Engine::IsMenuOpen(Engine::Menu::kMain);

            // Ground combat blocks a new preload, but the swinging door still needs its existing interior.
            const bool combatOrBusy =
                !player || player->IsDead() || !player->parentCell ||
                Engine::IsPlayerInDialogue() ||
                Engine::IsPlayerInSpaceCombatSafe();

            if (cfg.enabled && cfg.ship.landedEnabled &&
                !blockingUi && !combatOrBusy &&
                Engine::ClassifyInteriorCell(player->parentCell) == InteriorCellKind::kNotInterior &&
                player->parentCell->GetFormID() != curCellId) {
                auto* const playerWs = player->parentCell->cellWorldspace;
                auto* const doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorFormId);
                auto        homeShip = Engine::GetPlayerHomeShipSafe(player);
                const auto  doorBase = doorRef ? doorRef->GetBaseObject() : RE::NiPointer<RE::TESBoundObject>{};

                const auto approachKind = LandedApproachKindOf(doorBase ? doorBase->GetFormID() : 0u);

                const bool shipAndDoorOk =
                    playerWs != nullptr &&
                    IsApproachEnabled(approachKind, cfg.ship) &&
                    doorRef != nullptr && !doorRef->IsDisabled() && !doorRef->IsDeleted() &&
                    homeShip && homeShip->GetFormID() == curShipId &&
                    !homeShip->IsDisabled() && !homeShip->IsDeleted() &&
                    static_cast<bool>(homeShip->Get3D(false)) &&
                    homeShip->IsSpaceshipLanded() &&
                    !homeShip->IsSpaceshipDocked() &&
                    !homeShip->IsInSpace(true) &&
                    homeShip->GetParentWorldSpace() == playerWs;

                if (shipAndDoorOk) {
                    const float distMeters = player->GetPosition().GetDistance(doorRef->GetPosition());
                    if (IsWithinMeters(distMeters, kLandedCancelRadiusMeters)) {
                        bool demoted = false;
                        {
                            std::scoped_lock lock{ m_managedMutex };
                            if (m_managedShipHandle == curHandle &&
                                (m_managedMode == ManagedSubSceneMode::kPreMountedForBoard ||
                                 m_managedMode == ManagedSubSceneMode::kRetainedForReturnBay)) {
                                ClearDeferExitTrackingLocked();
                                m_managedMode = ManagedSubSceneMode::kApproach;
                                m_managedApproachKind = approachKind;
                                m_managedApproachDoorFormId = doorFormId;
                                m_managedMountedMs = Engine::NowMs();
                                demoted = true;
                            }
                        }
                        if (demoted) {
                            REX::DEBUG("[Ship] DEMOTE_TO_APPROACH prevMode={} ship=0x{:08X} cell=0x{:08X} door=0x{:08X} dist={:.1f}m reason='{}'",
                                ManagedModeName(curMode, ShipApproachPreMountKind::kNone), curShipId, curCellId, doorFormId, distMeters, reason ? reason : "");
                            return false;
                        }
                    }
                }
            }
        }

        return DetachManagedSubSceneIfNeeded(reason);
    }

    void ShipSubSceneManager::ArmDeferExitDetachForReturnBay(
        std::uint32_t shipHandle,
        std::uint32_t shipFormId,
        std::uint32_t shipCellFormId) noexcept
    {
        if (shipHandle == 0u || shipCellFormId == 0u) {
            return;
        }
        std::scoped_lock lock{ m_managedMutex };
        m_deferExitDetachActive = true;
        m_deferExitDetachShipHandle = shipHandle;
        m_deferExitDetachShipFormId = shipFormId;
        m_deferExitDetachCellFormId = shipCellFormId;
        m_deferExitDetachArmedMs = Engine::NowMs();
        m_exitReturnRetainedLast = false;
    }

    bool ShipSubSceneManager::ConsumeExitReturnBayRetained() noexcept
    {
        std::scoped_lock lock{ m_managedMutex };
        m_deferExitDetachActive = false;
        return std::exchange(m_exitReturnRetainedLast, false);
    }

    void ShipSubSceneManager::OnShipBoardCommitComplete(std::uint32_t shipCellFormId) noexcept
    {
        ManagedSubSceneMode      prevMode = ManagedSubSceneMode::kNone;
        ShipApproachPreMountKind prevKind = ShipApproachPreMountKind::kNone;
        std::uint32_t            shipId = 0u;
        {
            std::scoped_lock lock{ m_managedMutex };
            if (m_managedShipCellFormId == 0u || m_managedShipCellFormId != shipCellFormId) {
                return;
            }
            prevMode = m_managedMode;
            prevKind = m_managedApproachKind;
            shipId = m_managedShipFormId;
            ClearManagedTrackingLocked();
        }
        if (prevMode == ManagedSubSceneMode::kApproach) {
            REX::DEBUG("[Ship] Approach ownership handed to engine kind={} ship=0x{:08X} cell=0x{:08X}",
                ToString(prevKind), shipId, shipCellFormId);
        } else {
            REX::DEBUG("[Ship] Bay pre-mount ownership handed to engine ship=0x{:08X} cell=0x{:08X}",
                shipId, shipCellFormId);
        }
    }

    void ShipSubSceneManager::ClearManagedTrackingLocked() noexcept
    {
        m_managedMode = ManagedSubSceneMode::kNone;
        m_managedApproachKind = ShipApproachPreMountKind::kNone;
        m_managedShipHandle = 0u;
        m_managedShipFormId = 0u;
        m_managedShipCellFormId = 0u;
        m_managedApproachDoorFormId = 0u;
        m_managedMountedMs = 0.0;
    }

    void ShipSubSceneManager::ClearDeferExitTrackingLocked() noexcept
    {
        m_deferExitDetachActive = false;
        m_deferExitDetachShipHandle = 0u;
        m_deferExitDetachShipFormId = 0u;
        m_deferExitDetachCellFormId = 0u;
        m_deferExitDetachArmedMs = 0.0;
        m_exitReturnRetainedLast = false;
    }

    bool ShipSubSceneManager::DetachManagedSubSceneIfNeeded(const char* reason)
    {
        std::uint32_t            handle = 0u;
        std::uint32_t            shipId = 0u;
        std::uint32_t            cellId = 0u;
        double                   mountedMs = 0.0;
        ManagedSubSceneMode      prevMode = ManagedSubSceneMode::kNone;
        ShipApproachPreMountKind prevKind = ShipApproachPreMountKind::kNone;
        {
            std::scoped_lock lock{ m_managedMutex };
            ClearDeferExitTrackingLocked();
            if (m_managedShipHandle == 0u) {
                return false;
            }
            handle = m_managedShipHandle;
            shipId = m_managedShipFormId;
            cellId = m_managedShipCellFormId;
            mountedMs = m_managedMountedMs;
            prevMode = m_managedMode;
            prevKind = m_managedApproachKind;
            ClearManagedTrackingLocked();
        }

        // CRITICAL INVARIANT: Never detach a ship interior while the player is standing inside it!
        if (auto* const player = RE::PlayerCharacter::GetSingleton();
            player && player->parentCell && player->parentCell->GetFormID() == cellId) {
            REX::DEBUG("[Ship] DETACH_SKIPPED_PLAYER_INSIDE ship=0x{:08X} cell=0x{:08X} reason='{}'",
                shipId, cellId, reason ? reason : "unknown");
            return false;
        }

        const double t0 = Engine::NowMs();
        if (ShouldWaitForMountBeforeDetach(
                Engine::CellHasMountedSubScene(RE::TESForm::LookupByID<RE::TESObjectCELL>(cellId)), t0 - mountedMs)) {
            {
                std::scoped_lock lock{ m_managedMutex };
                m_pendingUnloads.push_back({ handle, shipId, cellId, mountedMs });
            }
            REX::DEBUG("[Ship] DETACH_WAITS mode={} ship=0x{:08X} cell=0x{:08X} reason='{}'",
                ManagedModeName(prevMode, prevKind), shipId, cellId, reason ? reason : "unknown");
            return false;
        }

        const bool   ok = Engine::DetachSpaceshipInteriorCellByHandle(handle);
        const double dt = Engine::NowMs() - t0;
        REX::DEBUG("[Ship] DETACH_MANAGED mode={} ship=0x{:08X} cell=0x{:08X} ok={} ms={:.2f} reason='{}'",
            ManagedModeName(prevMode, prevKind), shipId, cellId, ok, dt, reason ? reason : "");
        return ok;
    }

    bool ShipSubSceneManager::TakeBackPendingUnload(std::uint32_t shipCellFormId)
    {
        std::scoped_lock lock{ m_managedMutex };
        return std::erase_if(m_pendingUnloads,
                   [&](const PendingUnload& unload) { return unload.shipCellFormId == shipCellFormId; }) > 0u;
    }

    void ShipSubSceneManager::ServicePendingUnloads(double nowMs)
    {
        std::vector<PendingUnload> pending;
        {
            std::scoped_lock lock{ m_managedMutex };
            pending = m_pendingUnloads;
        }
        if (pending.empty() || Engine::IsWorldGoingAway() || ShipTransitionController::GetSingleton().IsPositionPlayerInFlight()) {
            return;
        }

        const auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto* const playerCell = player ? player->parentCell : nullptr;
        for (const auto& unload : pending) {
            // Once the player is aboard, the interior is the game's to unload.
            const bool playerInside = playerCell && playerCell->GetFormID() == unload.shipCellFormId;
            if (!playerInside &&
                ShouldWaitForMountBeforeDetach(
                    Engine::CellHasMountedSubScene(RE::TESForm::LookupByID<RE::TESObjectCELL>(unload.shipCellFormId)),
                    nowMs - unload.mountRequestedMs)) {
                continue;
            }
            if (TakeBackPendingUnload(unload.shipCellFormId) && !playerInside) {
                const bool ok = Engine::DetachSpaceshipInteriorCellByHandle(unload.shipHandle);
                REX::DEBUG("[Ship] DETACH_AFTER_LOAD ship=0x{:08X} cell=0x{:08X} ok={} afterMs={:.0f}",
                    unload.shipFormId, unload.shipCellFormId, ok, nowMs - unload.mountRequestedMs);
            }
        }
    }

    bool ShipSubSceneManager::HasAnyManagedSubScene() const noexcept
    {
        std::scoped_lock lock{ m_managedMutex };
        return m_managedShipHandle != 0u;
    }

    bool ShipSubSceneManager::HasManagedSubSceneForCell(std::uint32_t cellFormId) const noexcept
    {
        if (cellFormId == 0u) {
            return false;
        }
        std::scoped_lock lock{ m_managedMutex };
        return m_managedShipHandle != 0u && m_managedShipCellFormId == cellFormId;
    }

    void ShipSubSceneManager::ArmTransition(ShipTransitionDirection direction, double nowMs) noexcept
    {
        m_armedMs.store(nowMs, std::memory_order_relaxed);
        m_armedDirection.store(direction, std::memory_order_release);
        if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() == 0u) {
            Engine::WriteGlobalSkipLoadingScreen(1u);
        }
    }

    ShipTransitionDirection ShipSubSceneManager::TakeArmedTransition() noexcept
    {
        const auto direction = m_armedDirection.exchange(ShipTransitionDirection::kNone, std::memory_order_acq_rel);
        m_armedMs.store(0.0, std::memory_order_relaxed);
        return direction;
    }

    void ShipSubSceneManager::DisarmTransition() noexcept
    {
        if (TakeArmedTransition() != ShipTransitionDirection::kNone &&
            Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() != 0u) {
            Engine::WriteGlobalSkipLoadingScreen(0u);
        }
    }

    void ShipSubSceneManager::ArmCockpitTransition(
        Engine::TeleportRequestView& request,
        ShipTransitionDirection      direction) noexcept
    {
        request.skipLoadingScreen = 1u;
        request.allowTravelAutosave = 1u;
        ArmTransition(direction, Engine::NowMs());
    }

    bool ShipSubSceneManager::IsScopedDockedCockpitActive(std::uint32_t& outDoorId) const noexcept
    {
        outDoorId = m_scopedDockedCockpitDoorId;
        return m_scopedDockedCockpitActive;
    }

    void ShipSubSceneManager::OnPositionPlayerCompleted(
        double nowMs,
        bool   wasSeamlessShip,
        bool   wasLandedExit,
        double totalMs,
        double moveIntMs,
        double moveExtMs,
        bool   loadMenuOpened,
        bool   faderOpened)
    {
        m_lastPositionPlayerEndMs = nowMs;
        if (wasSeamlessShip) {
            const auto n = m_completedCount.fetch_add(1u, std::memory_order_relaxed) + 1u;
            REX::INFO("[Ship] Transition #{} COMPLETE landedExit={} totalMs={:.2f} moveIntMs={:.2f} moveExtMs={:.2f} loadMenu={} fader={}",
                n, wasLandedExit, totalMs, moveIntMs, moveExtMs, loadMenuOpened, faderOpened);
            m_settlingFrames = 10;
            m_settlingLastMs = nowMs;
            m_settlingLongestMs = 0.0;
        }
    }

    void ShipSubSceneManager::OnSpaceshipEditorMenuChanged() noexcept
    {
        m_landedEntrancesOutdated = true;
        m_cachedDockedDoorSrcCellId = 0u;
        m_cachedDockedDoorPartnerId = 0u;
        m_cachedDockedDoorFormId = 0u;
        m_cachedDockedDoorScanMs = 0.0;
    }

    void ShipSubSceneManager::OnCellEvict(std::uint32_t cellFormId, const char* reason)
    {
        if (cellFormId == 0u) {
            return;
        }
        std::scoped_lock lock{ m_managedMutex };
        if (m_managedShipCellFormId == cellFormId) {
            REX::DEBUG("[Ship] Cleared managed tracking on cell eviction cell=0x{:08X} reason='{}'",
                cellFormId, reason ? reason : "");
            ClearManagedTrackingLocked();
        }
        if (m_deferExitDetachCellFormId == cellFormId) {
            ClearDeferExitTrackingLocked();
        }
        std::erase_if(m_pendingUnloads, [&](const PendingUnload& unload) { return unload.shipCellFormId == cellFormId; });
    }

    void ShipSubSceneManager::OnPreSave(double nowMs, const char* reason)
    {
        m_lastPreSaveMs = nowMs;
        (void)DetachManagedSubSceneIfNeeded(reason ? reason : "pre-save");
        ServicePendingUnloads(nowMs);
    }

    void ShipSubSceneManager::OnWorldTeardown(double nowMs, const char* reason)
    {
        m_lastWorldTeardownMs = nowMs;
        DisarmTransition();
        m_landedEntrancesOutdated = true;
        m_cachedDockedDoorFormId = 0u;

        bool hadManaged = false;
        {
            std::scoped_lock lock{ m_managedMutex };
            hadManaged = (m_managedShipHandle != 0u || m_deferExitDetachActive || !m_pendingUnloads.empty());
            ClearManagedTrackingLocked();
            ClearDeferExitTrackingLocked();
            m_pendingUnloads.clear();
        }
        if (hadManaged) {
            REX::DEBUG("[Ship] Cleared managed tracking on world teardown (no detach) reason='{}'",
                reason ? reason : "");
        }
    }

    void ShipSubSceneManager::OnFrame(double nowMs, bool walkThroughBusy)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope sceneTime{ Bench::Kind::kScene };
#endif
        // Work a transition leaves for later shows as a long frame right after it, which totalMs does not include.
        if (m_settlingFrames > 0) {
            m_settlingLongestMs = (std::max)(m_settlingLongestMs, nowMs - m_settlingLastMs);
            m_settlingLastMs = nowMs;
            if (--m_settlingFrames == 0) {
                const auto text = std::format(
                    "[Ship] Transition #{} SETTLED longestFrameMs={:.2f}", m_completedCount.load(), m_settlingLongestMs);
                if (m_settlingLongestMs >= kSlowTransitionMs) {
                    REX::WARN("{}", text);
                } else {
                    REX::DEBUG("{}", text);
                }
            }
        }

        bool armed = m_armedDirection.load(std::memory_order_acquire) != ShipTransitionDirection::kNone;
        if (armed && IsMoveRequestStale(nowMs - m_armedMs.load(std::memory_order_relaxed))) {
            DisarmTransition();
            armed = false;
        }

        // Expire stale deferred exit detach (> 4 s). The exit itself may still be waiting for a message box to close. The game
        // can also run this in the middle of the move, which is no longer armed then.
        if (!armed && !ShipTransitionController::GetSingleton().IsPositionPlayerInFlight()) {
            std::scoped_lock lock{ m_managedMutex };
            if (m_deferExitDetachActive && (nowMs - m_deferExitDetachArmedMs) > 4000.0) {
                ClearDeferExitTrackingLocked();
            }
        }

        ServiceApproachPreMount(nowMs, walkThroughBusy);
        ServicePendingUnloads(nowMs);  // last, so that someone who has come back keeps the interior
    }

    void ShipSubSceneManager::ServiceApproachPreMount(double nowMs, bool walkThroughBusy)
    {
        if ((nowMs - m_lastApproachEvalMs) < 100.0) {
            return;
        }
        m_lastApproachEvalMs = nowMs;
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope evalTime{ Bench::Kind::kApproach };
#endif
        const auto  cfg = ConfigManager::GetSingleton().Get();
        auto* const player = RE::PlayerCharacter::GetSingleton();
        auto* const main = RE::Main::GetSingleton();

        if (Engine::IsWorldGoingAway()) {
            m_landedApproach = {};
            std::scoped_lock lock{ m_managedMutex };
            ClearManagedTrackingLocked();
            ClearDeferExitTrackingLocked();
            m_pendingUnloads.clear();
            return;
        }
        // Nobody goes anywhere while the game is paused. Saving, loading and the ship builder unload the ship by themselves.
        if (main->isGameMenuPaused) {
            return;
        }
        const bool loading = Engine::IsMenuOpen(Engine::Menu::kLoading);
        if (loading && ShipTransitionController::GetSingleton().IsPositionPlayerInFlight()) {
            return;
        }

        // 1. Service active approach pre-mount lifecycle & hysteresis first.
        ManagedSubSceneMode      curMode = ManagedSubSceneMode::kNone;
        ShipApproachPreMountKind curKind = ShipApproachPreMountKind::kNone;
        std::uint32_t            curShipId = 0u;
        std::uint32_t            curCellId = 0u;
        std::uint32_t            curDoorId = 0u;
        {
            std::scoped_lock lock{ m_managedMutex };
            curMode = m_managedMode;
            curKind = m_managedApproachKind;
            curShipId = m_managedShipFormId;
            curCellId = m_managedShipCellFormId;
            curDoorId = m_managedApproachDoorFormId;
        }

        if (curMode == ManagedSubSceneMode::kApproach && player && player->parentCell &&
            player->parentCell->GetFormID() == curCellId) {
            OnShipBoardCommitComplete(curCellId);
            return;
        }
        // A held bay neither cancels its approach nor starts a new one.
        if (walkThroughBusy) {
            m_landedApproach = {};
            return;
        }

        const auto wantsInterior = [&](const LandedApproach::Entrance& entrance, Vec3 pos, bool loaded, bool busy) {
#ifdef OSF_SHIP_PROFILE
            // The stationary comparison holds each requested state without moving the player.
            if (Bench::g_capture) {
                const auto request = InterlockedCompareExchange(&Bench::g_capture->request, 0, 0);
                if (request == 1 || request == 2) {
                    return request == 2;
                }
            }
#endif
            return m_landedApproach.WantsInterior(entrance, pos, nowMs, loaded, busy);
        };

        const bool blockingUi = loading || Engine::ReadGlobalLoadingScreenActive() != 0u ||
                                Engine::IsMenuOpen(Engine::Menu::kSpaceshipEditor) || Engine::IsMenuOpen(Engine::Menu::kFader) ||
                                Engine::IsMenuOpen(Engine::Menu::kDialogue);
        const bool inSpaceCombat = Engine::IsPlayerInSpaceCombatSafe();
        if (curMode == ManagedSubSceneMode::kApproach) {
            const bool featureEnabled = cfg.enabled && LoadsShipAhead(curKind, cfg.ship);

            bool  stillValidState = false;
            bool  keepLoaded = true;
            float distMeters = 9999.0f;
            if (player && player->parentCell) {
                const auto playerPos = player->GetPosition();
                auto       homeShip = Engine::GetPlayerHomeShipSafe(player);
                if (IsLandedApproach(curKind)) {
                    const auto  curPlayerKind = Engine::ClassifyInteriorCell(player->parentCell);
                    auto* const curWs = (curPlayerKind == InteriorCellKind::kNotInterior) ? player->parentCell->cellWorldspace : nullptr;
                    if (curWs != nullptr && homeShip &&
                        homeShip->GetFormID() == curShipId &&
                        !homeShip->IsDisabled() && !homeShip->IsDeleted() &&
                        static_cast<bool>(homeShip->Get3D(false)) &&
                        homeShip->IsSpaceshipLanded() &&
                        !homeShip->IsSpaceshipDocked() &&
                        !homeShip->IsInSpace(true) &&
                        homeShip->GetParentWorldSpace() == curWs) {
                        if (auto* doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(curDoorId);
                            doorRef && !doorRef->IsDisabled() && !doorRef->IsDeleted()) {
                            const auto base = doorRef->GetBaseObject();
                            const auto pos = doorRef->GetPosition();
                            stillValidState = base && !Engine::IsDoorBarred(*doorRef);
                            distMeters = playerPos.GetDistance(pos);
                            if (stillValidState) {
                                keepLoaded = wantsInterior(
                                    { curShipId, curDoorId, base->GetFormID(), ToVec3(pos), doorRef->GetAngleZ() },
                                    ToVec3(playerPos), true, player->IsDead() || Engine::IsPlayerInCombat(player) || Engine::IsPlayerInDialogue());
                            }
                        }
                    }
                } else if (homeShip && !homeShip->IsDisabled() && !homeShip->IsDeleted() &&
                           static_cast<bool>(homeShip->Get3D(false)) &&
                           !homeShip->IsSpaceshipLanded() &&
                           homeShip->IsSpaceshipDocked() &&
                           homeShip->IsInSpace(true)) {
                    auto* const partner = Engine::GetDockedPartnerShipRef(homeShip.get());
                    const bool  shipMatches =
                        (curKind == ShipApproachPreMountKind::kDockedBoardPartner)
                            ? (partner != nullptr && partner->GetFormID() == curShipId)
                            : (partner != nullptr && homeShip->GetFormID() == curShipId);
                    if (shipMatches) {
                        if (auto* doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(curDoorId);
                            doorRef && !doorRef->IsDisabled() && !doorRef->IsDeleted() &&
                            doorRef->parentCell == player->parentCell) {
                            stillValidState = true;
                            distMeters = playerPos.GetDistance(doorRef->GetPosition());
                        }
                    }
                }
            }

            if (!keepLoaded || ShouldCancelShipApproachPreMount(
                    curKind, featureEnabled, stillValidState, blockingUi, inSpaceCombat, distMeters)) {
                (void)DetachManagedSubSceneIfNeeded(
                    !featureEnabled  ? "approach not wanted" :
                    !stillValidState ? "approach ship state changed" :
                    blockingUi       ? "approach blocking UI" :
                    inSpaceCombat    ? "approach space combat" :
                                       "approach walk-away");
            }
            return;
        }

        // 2. Do not mount a new approach target while another managed sub-scene, walk-through, or cooldown is active.
        if (HasAnyManagedSubScene() || !cfg.enabled ||
            blockingUi || inSpaceCombat || !player || !player->parentCell || player->IsDead()) {
            return;
        }
        if ((nowMs - m_lastPreSaveMs) < 1000.0 ||
            (nowMs - m_lastWorldTeardownMs) < 1500.0 ||
            (nowMs - m_lastPositionPlayerEndMs) < 500.0) {
            return;
        }

        auto homeShip = Engine::GetPlayerHomeShipSafe(player);
        if (!homeShip || homeShip->IsDisabled() || homeShip->IsDeleted() ||
            !static_cast<bool>(homeShip->Get3D(false))) {
            return;
        }

        auto* const hs = homeShip.get();
        const auto  playerPos = player->GetPosition();
        const auto  playerCellKind = Engine::ClassifyInteriorCell(player->parentCell);

        auto tryMountCandidate = [&](ShipApproachPreMountKind kind,
                                     RE::TESObjectREFR*       targetShip,
                                     std::uint32_t            targetHandle,
                                     const Engine::DoorInfo&  doorInfo,
                                     float                    distMeters) {
            if (!targetShip || targetHandle == 0u || !doorInfo.destCell) {
                return;
            }
            ShipApproachPreMountInput in{};
            in.kind = kind;
            in.playerBusy = Engine::IsPlayerInCombat(player) || Engine::IsPlayerInDialogue();
            in.doorBarred = doorInfo.isBarred;
            in.destIsStarstation = Engine::IsStarstation(*targetShip);
            in.destCellFormId = doorInfo.destCellFormId;
            if (IsLandedApproach(kind) &&
                !wantsInterior({ targetShip->GetFormID(), doorInfo.doorFormId, doorInfo.baseFormId,
                                   ToVec3(doorInfo.doorPos), doorInfo.doorRot.z },
                    ToVec3(playerPos), false, in.playerBusy || in.doorBarred)) {
                return;
            }
            in.destAlreadyMounted = Engine::CellHasMountedSubScene(doorInfo.destCell);
            in.distMeters = distMeters;
            in.availPhysMB = Engine::QueryAvailablePhysicalMemoryMB();

            const auto res = EvaluateShipApproachPreMount(in);
            if (m_lastApproachDoorId != doorInfo.doorFormId || m_lastApproachReason != res.reason) {
                m_lastApproachDoorId = doorInfo.doorFormId;
                m_lastApproachReason = res.reason;
                if (!res.eligible && res.reason != ShipApproachRejectReason::kOutOfTriggerRadius) {
                    REX::DEBUG("[Ship] Approach PREMOUNT_SKIP reason={} kind={} ship=0x{:08X} door=0x{:08X} dist={:.1f}m freeMB={} minFreeMB={}",
                        ToString(res.reason), ToString(kind), targetShip->GetFormID(), doorInfo.doorFormId,
                        distMeters, in.availPhysMB, kPreMountMinFreeMB);
                }
            }
            if (!res.eligible) {
                return;
            }

            const double t0 = Engine::NowMs();
            const bool   loadedOrLoading = TakeBackPendingUnload(doorInfo.destCellFormId) || res.adopt;
            if (!loadedOrLoading && !Engine::AttachSpaceshipInteriorCell(targetShip)) {
                return;
            }
            const double attachMs = Engine::NowMs() - t0;

            {
                std::scoped_lock lock{ m_managedMutex };
                m_managedMode = ManagedSubSceneMode::kApproach;
                m_managedApproachKind = kind;
                m_managedShipHandle = targetHandle;
                m_managedShipFormId = targetShip->GetFormID();
                m_managedShipCellFormId = doorInfo.destCellFormId;
                m_managedApproachDoorFormId = doorInfo.doorFormId;
                m_managedMountedMs = Engine::NowMs();
            }
            if (loadedOrLoading) {
                REX::DEBUG("[Ship] Approach PREMOUNT_ADOPT kind={} ship=0x{:08X} cell=0x{:08X} door=0x{:08X} dist={:.1f}m",
                    ToString(kind), targetShip->GetFormID(), doorInfo.destCellFormId, doorInfo.doorFormId, distMeters);
                return;
            }

            REX::DEBUG("[Ship] Approach PREMOUNT_OK kind={} ship=0x{:08X} cell=0x{:08X} door=0x{:08X} dist={:.1f}m attachMs={:.2f} freeMB={}",
                ToString(kind), targetShip->GetFormID(), doorInfo.destCellFormId,
                doorInfo.doorFormId, distMeters, attachMs, in.availPhysMB);
        };

        // 3. Case A — The player's own landed ship, for the nearest of its entrances
        if (playerCellKind == InteriorCellKind::kNotInterior) {
            if (!cfg.ship.landedEnabled || cfg.ship.performanceMode) {
                return;
            }
            if (!hs->IsSpaceshipLanded() || hs->IsSpaceshipDocked() || hs->IsInSpace(true)) {
                return;
            }
            auto* const playerWs = player->parentCell->cellWorldspace;
            if (!playerWs || hs->GetParentWorldSpace() != playerWs) {
                return;
            }
            if (!IsWithinMeters(playerPos.GetDistance(hs->GetPosition()), kLandedPreMountRadiusMeters + 60.0f)) {
                return;
            }

            struct Entrance
            {
                Engine::DoorInfo         door{};
                std::uint32_t            shipHandle{ 0 };
                ShipApproachPreMountKind kind{ ShipApproachPreMountKind::kNone };
                float                    distMeters{ 0.0f };
            };
            const auto inspectEntrance = [&](RE::TESObjectREFR* ref) -> std::optional<Entrance> {
                if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
                    return std::nullopt;
                }
                const auto base = ref->GetBaseObject();
                if (!base || !base->Is(RE::FormType::kDOOR)) {
                    return std::nullopt;
                }
                Entrance entrance{ .kind = LandedApproachKindOf(base->GetFormID()) };
                auto&    door = entrance.door;
                if (!IsApproachEnabled(entrance.kind, cfg.ship) ||
                    !Engine::InspectDoor(ref, door) || door.isExteriorDest ||
                    door.destCellKind != InteriorCellKind::kSpaceshipInterior || !door.destCell) {
                    return std::nullopt;
                }
                // These are left to the game, and moving the player its way unloads the ship first.
                if (door.transitionCell || door.skipsLoadScreen) {
                    return std::nullopt;
                }
                entrance.shipHandle = Engine::LookupSpaceshipHandleByCellPtr(door.destCell);
                if (entrance.shipHandle == 0u || Engine::ResolveLinkedDoor(entrance.shipHandle).get() != hs) {
                    return std::nullopt;
                }
                entrance.distMeters = playerPos.GetDistance(door.doorPos);
                return entrance;
            };

            const std::uint32_t shipId = hs->GetFormID();
            const std::uint32_t shipCellId = hs->parentCell ? hs->parentCell->GetFormID() : 0u;
            if (m_landedEntrancesOutdated.exchange(false) ||
                m_landedEntrancesShipId != shipId || m_landedEntrancesCellId != shipCellId ||
                (m_landedEntranceIds.empty() && (nowMs - m_landedEntrancesScanMs) >= 3000.0)) {
                m_landedEntrancesShipId = shipId;
                m_landedEntrancesCellId = shipCellId;
                m_landedEntrancesScanMs = nowMs;
                m_landedApproach = {};
#ifdef OSF_SHIP_PROFILE
                const Bench::Scope landedScan{ Bench::Kind::kLandedScan };
#endif
                m_landedEntranceIds.clear();
                for (auto* const cell : Engine::CollectLandedShipCells(hs, playerWs, player->parentCell)) {
                    cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                        if (inspectEntrance(ref.get())) {
                            m_landedEntranceIds.push_back(ref->GetFormID());
                        }
                        return RE::BSContainer::ForEachResult::kContinue;
                    });
                }
            }

            // One that is barred only counts when there is no other.
            std::optional<Entrance> nearest;
            const auto              consider = [&](RE::TESObjectREFR* ref) {
                const auto entrance = inspectEntrance(ref);
                if (entrance && (!nearest || std::pair{ entrance->door.isBarred, entrance->distMeters } <
                                                 std::pair{ nearest->door.isBarred, nearest->distMeters })) {
                    nearest = entrance;
                }
                return entrance.has_value();
            };
            for (const std::uint32_t doorId : m_landedEntranceIds) {
                if (!consider(RE::TESForm::LookupByID<RE::TESObjectREFR>(doorId))) {
                    m_landedEntranceIds.clear();  // the ship has changed, so look for all of them again
                    break;
                }
            }
            (void)consider(player->crosshairRef);

            if (nearest) {
                tryMountCandidate(nearest->kind, hs, nearest->shipHandle, nearest->door, nearest->distMeters);
            }
            return;
        }

        // 4. Case B — Docked in-space home ship <-> partner vessel / starstation
        if (playerCellKind == InteriorCellKind::kSpaceshipInterior && cfg.ship.dockedEnabled) {
            if (hs->IsSpaceshipLanded() || !hs->IsSpaceshipDocked() || !hs->IsInSpace(true)) {
                return;
            }
            auto* const partner = Engine::GetDockedPartnerShipRef(hs);
            if (!partner || partner == hs || partner->IsDisabled() || partner->IsDeleted()) {
                return;
            }

            const auto               srcShip = Engine::GetShipOfCell(player->parentCell);
            ShipApproachPreMountKind kind = ShipApproachPreMountKind::kNone;
            RE::TESObjectREFR*       targetShip = nullptr;
            if (srcShip.get() == hs) {
                kind = ShipApproachPreMountKind::kDockedBoardPartner;
                targetShip = partner;
            } else if (srcShip.get() == partner) {
                kind = ShipApproachPreMountKind::kDockedReturnHome;
                targetShip = hs;
            } else {
                return;
            }

            const std::uint32_t srcCellId = player->parentCell->GetFormID();
            const std::uint32_t partnerId = partner->GetFormID();

            auto validateDockedAirlockDoor = [&](RE::TESObjectREFR* ref, Engine::DoorInfo& outInfo, std::uint32_t& outHandle) -> bool {
                if (!ref || ref->IsDisabled() || ref->IsDeleted() || ref->parentCell != player->parentCell) {
                    return false;
                }
                const auto base = ref->GetBaseObject();
                if (!base || !base->Is(RE::FormType::kDOOR)) {
                    return false;
                }
                if (!Engine::InspectDoor(ref, outInfo) || outInfo.isExteriorDest ||
                    !outInfo.destCell || outInfo.destCell == player->parentCell || outInfo.transitionCell ||
                    outInfo.destCellKind != InteriorCellKind::kSpaceshipInterior) {
                    return false;
                }
                const std::uint32_t h = Engine::LookupSpaceshipHandleByCellPtr(outInfo.destCell);
                if (h == 0u) {
                    return false;
                }
                auto ownerRef = Engine::ResolveLinkedDoor(h);
                if (!ownerRef || ownerRef.get() != targetShip) {
                    return false;
                }
                outHandle = h;
                return true;
            };

            Engine::DoorInfo foundInfo{};
            std::uint32_t    foundHandle = 0u;
            bool             found = false;

            if (m_cachedDockedDoorSrcCellId == srcCellId &&
                m_cachedDockedDoorPartnerId == partnerId &&
                m_cachedDockedDoorFormId != 0u) {
                if (auto* cachedRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_cachedDockedDoorFormId);
                    validateDockedAirlockDoor(cachedRef, foundInfo, foundHandle)) {
                    found = true;
                } else {
                    m_cachedDockedDoorFormId = 0u;
                }
            }
            if (!found && player->crosshairRef) {
                found = validateDockedAirlockDoor(player->crosshairRef, foundInfo, foundHandle);
            }
            if (!found && (m_cachedDockedDoorSrcCellId != srcCellId ||
                           m_cachedDockedDoorPartnerId != partnerId ||
                           (nowMs - m_cachedDockedDoorScanMs) >= 3000.0)) {
                m_cachedDockedDoorSrcCellId = srcCellId;
                m_cachedDockedDoorPartnerId = partnerId;
                m_cachedDockedDoorScanMs = nowMs;
#ifdef OSF_SHIP_PROFILE
                const Bench::Scope dockedScan{ Bench::Kind::kDockedScan };
#endif
                player->parentCell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                    if (ref && validateDockedAirlockDoor(ref.get(), foundInfo, foundHandle)) {
                        found = true;
                        return RE::BSContainer::ForEachResult::kStop;
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }

            if (found) {
                m_cachedDockedDoorSrcCellId = srcCellId;
                m_cachedDockedDoorPartnerId = partnerId;
                m_cachedDockedDoorFormId = foundInfo.doorFormId;
                tryMountCandidate(
                    kind, targetShip, foundHandle, foundInfo,
                    playerPos.GetDistance(foundInfo.doorPos));
            }
        }
    }

    // A struct inside the class, so that the hooks can use its private state.
    struct ShipSubSceneManager::Hooks
    {
        // [R] at the door of a landed ship, and at the airlock to a docked one
        struct CockpitBoardSwapReq
        {
            static void Modified(void* playerSlot, Engine::TeleportRequestView* localReq)
            {
                auto&       self = GetSingleton();
                const auto  cfg = ConfigManager::GetSingleton().Get();

                if (cfg.enabled &&
                    localReq != nullptr &&
                    localReq->worldSpace == nullptr &&
                    localReq->interiorCell != nullptr &&
                    localReq->skipLoadingScreen == 0u) {
                    auto* const player = RE::PlayerCharacter::GetSingleton();
                    const auto  playerCellKind = Engine::ClassifyInteriorCell(player ? player->parentCell : nullptr);

                    if (playerCellKind == InteriorCellKind::kNotInterior) {
                        const auto ctx = self.EvaluateLiveLandedProbe(
                            ShipTransitionDirection::kBoardCockpit, player, nullptr, localReq);
                        if (ctx.result.eligible) {
                            self.ArmCockpitTransition(*localReq, ShipTransitionDirection::kBoardCockpit);
                            REX::DEBUG("[Ship] BoardCockpit SEAMLESS ship=0x{:08X} cell=0x{:08X}",
                                ctx.shipFormId, ctx.shipCellFormId);
                        } else {
                            REX::INFO("[Ship] BoardCockpit REJECT reason={}", ToString(ctx.result.reason));
                        }
                    } else {
                        const auto ctx = self.EvaluateLiveDockedProbe(
                            ShipTransitionDirection::kDockedReturnCockpit, player, nullptr, localReq);
                        if (ctx.result.eligible) {
                            self.ArmCockpitTransition(*localReq, ShipTransitionDirection::kDockedReturnCockpit);
                            REX::DEBUG("[Ship] DockedReturnCockpit SEAMLESS homeShip=0x{:08X} cell=0x{:08X}",
                                ctx.homeShipFormId, ctx.destCellFormId);
                        } else {
                            REX::INFO("[Ship] DockedReturnCockpit REJECT reason={}", ToString(ctx.result.reason));
                        }
                    }
                }

                Original(playerSlot, localReq);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::UIMenuShipLoadToCockpit), Engine::Offsets::kCockpitBoardSwapReqCall, Modified };
        };

        // [X] Exit Ship while landed
        struct TakeoffExitSwapReq
        {
            static void Modified(void* playerSlot, Engine::TeleportRequestView* localReq)
            {
                auto&       self = GetSingleton();
                const auto  cfg = ConfigManager::GetSingleton().Get();

                if (cfg.enabled &&
                    localReq != nullptr &&
                    localReq->worldSpace != nullptr &&
                    localReq->interiorCell == nullptr &&
                    localReq->skipLoadingScreen == 0u) {
                    auto* const player = RE::PlayerCharacter::GetSingleton();
                    const auto  ctx = self.EvaluateLiveLandedProbe(
                        ShipTransitionDirection::kExitCockpit, player, nullptr, localReq);
                    if (ctx.result.eligible) {
                        self.ArmCockpitTransition(*localReq, ShipTransitionDirection::kExitCockpit);
                        REX::DEBUG("[Ship] ExitCockpit SEAMLESS ship=0x{:08X} ws=0x{:08X}",
                            ctx.shipFormId, localReq->worldSpace->GetFormID());
                    } else {
                        REX::INFO("[Ship] ExitCockpit REJECT reason={}", ToString(ctx.result.reason));
                    }
                }

                Original(playerSlot, localReq);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::TakeoffMenu_ExitShip_Travel), Engine::Offsets::kTakeoffExitSwapReqCall, Modified };
        };

        // [X] Board while docked
        struct DockedCockpitBoardDoorTeleport
        {
            static void Modified(void* baseDoor, std::uint32_t doorRefHandle)
            {
                auto&       self = GetSingleton();
                const auto  cfg = ConfigManager::GetSingleton().Get();

                // The docked airlock has a door to the same vessel, and the game takes the first that it finds.
                if (const auto door = Engine::ResolveLinkedDoor(doorRefHandle)) {
                    if (const auto behind = DockedAirlock::FindDockingDoorBehind(door->GetFormID()); behind != 0u) {
                        doorRefHandle = behind;
                    }
                }

                RE::DoorTeleportData* teleport = nullptr;
                std::uint32_t         doorId = 0u;

                if (cfg.enabled && doorRefHandle != 0u) {
                    if (auto doorRef = Engine::ResolveLinkedDoor(doorRefHandle); doorRef) {
                        Engine::DoorInfo info{};
                        if (Engine::InspectDoor(doorRef.get(), info) && info.teleportData != nullptr) {
                            auto* const player = RE::PlayerCharacter::GetSingleton();
                            const auto  ctx = self.EvaluateLiveDockedProbe(
                                ShipTransitionDirection::kDockedBoardCockpit, player, &info, nullptr);
                            if (ctx.result.eligible) {
                                teleport = info.teleportData;
                                doorId = info.doorFormId;
                                self.ArmTransition(ShipTransitionDirection::kDockedBoardCockpit, Engine::NowMs());
                                REX::DEBUG("[Ship] DockedBoardCockpit SEAMLESS door=0x{:08X} partner=0x{:08X} dest=0x{:08X}",
                                    doorId, ctx.destShipFormId, ctx.destCellFormId);
                            } else {
                                REX::INFO("[Ship] DockedBoardCockpit REJECT reason={}", ToString(ctx.result.reason));
                            }
                        }
                    }
                }

                if (!teleport) {
                    Original(baseDoor, doorRefHandle);
                    return;
                }

                const auto flagsBefore = teleport->flags;
                teleport->flags.set(RE::DoorTeleportData::Flag::kNoLoadScreen);
                self.m_scopedDockedCockpitActive = true;
                self.m_scopedDockedCockpitDoorId = doorId;
                Original(baseDoor, doorRefHandle);
                teleport->flags = flagsBefore;
                self.m_scopedDockedCockpitActive = false;
                self.m_scopedDockedCockpitDoorId = 0u;
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::TakeoffMenu_BoardDocked), Engine::Offsets::kDockedBoardDoorTeleportCall, Modified };
        };

        // The unload of the ship's interior on the way out
        struct SwitchExtDetachShipInterior
        {
            static void Modified(std::uint32_t shipHandle)
            {
                auto& self = GetSingleton();
                {
                    std::scoped_lock lock{ self.m_managedMutex };
                    if (self.m_deferExitDetachActive &&
                        shipHandle != 0u &&
                        shipHandle == self.m_deferExitDetachShipHandle) {
                        self.m_deferExitDetachActive = false;
                        self.m_managedMode = ManagedSubSceneMode::kRetainedForReturnBay;
                        self.m_managedApproachKind = ShipApproachPreMountKind::kNone;
                        self.m_managedShipHandle = shipHandle;
                        self.m_managedShipFormId = self.m_deferExitDetachShipFormId;
                        self.m_managedShipCellFormId = self.m_deferExitDetachCellFormId;
                        self.m_managedMountedMs = Engine::NowMs();
                        self.m_exitReturnRetainedLast = true;
                        REX::DEBUG("[Ship] DEFER_EXIT_DETACH ship=0x{:08X} cell=0x{:08X} (return bay live behind Door B)",
                            self.m_managedShipFormId, self.m_managedShipCellFormId);
                        return;
                    }
                }
                Original(shipHandle);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::SwitchExteriorGrid), Engine::Offsets::kSwitchExtDetachShipCellCall, Modified };
        };
    };

    bool ShipSubSceneManager::AreHooksInstalled()
    {
        return Engine::AreInstalled<
            Hooks::CockpitBoardSwapReq, Hooks::TakeoffExitSwapReq, Hooks::DockedCockpitBoardDoorTeleport, Hooks::SwitchExtDetachShipInterior>();
    }
}
