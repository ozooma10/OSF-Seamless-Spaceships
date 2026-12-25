#include "ShipSubSceneManager.h"

#include "Config.h"
#include "ShipTransitionController.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace OSF::Seamless
{
    namespace
    {
        [[nodiscard]] float Dist3DSafe(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
        {
            const float dx = a.x - b.x;
            const float dy = a.y - b.y;
            const float dz = a.z - b.z;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (!std::isfinite(d2) || d2 < 0.0f) {
                return 9999.0f;
            }
            return std::sqrt(d2);
        }

        [[nodiscard]] RE::NiPoint3 TransformShipLocalExitPos(
            const RE::TESObjectREFR* shipRef,
            const RE::NiPoint3&      localOffset) noexcept
        {
            const auto shipPos = shipRef->GetPosition();
            if (!std::isfinite(localOffset.x) || !std::isfinite(localOffset.y) || !std::isfinite(localOffset.z) ||
                std::fabs(localOffset.x) > 200.0f || std::fabs(localOffset.y) > 200.0f ||
                std::fabs(localOffset.z) > 200.0f) {
                return shipPos;
            }
            const auto  shipRot = shipRef->GetAngle();
            const float c = std::cos(shipRot.z);
            const float s = std::sin(shipRot.z);
            return RE::NiPoint3{
                shipPos.x + localOffset.x * c + localOffset.y * s,
                shipPos.y - localOffset.x * s + localOffset.y * c,
                shipPos.z + localOffset.z
            };
        }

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

            outDestGridAttached = std::ranges::any_of(Engine::CollectAttachedGridCells(targetWs), [&](const auto* cell) {
                const auto* const at = cell->cellData.exterior;
                return at && at->cellX == gx && at->cellY == gy;
            });
        }

        [[nodiscard]] constexpr bool IsApproachPreMountMode(ShipSubSceneManager::ManagedSubSceneMode mode) noexcept
        {
            return mode == ShipSubSceneManager::ManagedSubSceneMode::kApproachLandedVerticalBay ||
                   mode == ShipSubSceneManager::ManagedSubSceneMode::kApproachLandedHorizontalBay ||
                   mode == ShipSubSceneManager::ManagedSubSceneMode::kApproachDockedBoardPartner ||
                   mode == ShipSubSceneManager::ManagedSubSceneMode::kApproachDockedReturnHome;
        }

        [[nodiscard]] constexpr const char* ManagedModeName(ShipSubSceneManager::ManagedSubSceneMode mode) noexcept
        {
            switch (mode) {
            case ShipSubSceneManager::ManagedSubSceneMode::kNone:
                return "None";
            case ShipSubSceneManager::ManagedSubSceneMode::kPreMountedForBoard:
                return "PreMountedForBoard";
            case ShipSubSceneManager::ManagedSubSceneMode::kRetainedForReturnBay:
                return "RetainedForReturnBay";
            case ShipSubSceneManager::ManagedSubSceneMode::kApproachLandedVerticalBay:
                return "ApproachLandedVerticalBay";
            case ShipSubSceneManager::ManagedSubSceneMode::kApproachLandedHorizontalBay:
                return "ApproachLandedHorizontalBay";
            case ShipSubSceneManager::ManagedSubSceneMode::kApproachDockedBoardPartner:
                return "ApproachDockedBoardPartner";
            case ShipSubSceneManager::ManagedSubSceneMode::kApproachDockedReturnHome:
                return "ApproachDockedReturnHome";
            }
            return "Unknown";
        }
    }

    ShipSubSceneManager& ShipSubSceneManager::GetSingleton()
    {
        static ShipSubSceneManager instance;
        return instance;
    }

    void ShipSubSceneManager::InstallHooks()
    {
        m_status = ShipHookStatus{};
        m_status.helpersVerified = Engine::VerifyShipBoardingHelpers();
        m_status.subSceneHelpersVerified = Engine::VerifyShipSubSceneHelpers();

        auto& trampoline = REL::GetTrampoline();

        if (m_status.helpersVerified) {
            const auto expectedSwap = REL::ID(Engine::IDs::SwapTeleportRequest).address();

            // 1. UIMenuShipLoadToCockpit (86522) + 0x0211 -> SwapTeleportRequest (landed [R] & docked return [R])
            {
                const auto     callsite = REL::ID(Engine::IDs::UIMenuShipLoadToCockpit).address() +
                                          static_cast<std::uintptr_t>(Engine::Offsets::kCockpitBoardSwapReqCall);
                std::uintptr_t actualTarget = 0u;
                if (Engine::VerifyCallRel32(callsite, expectedSwap, actualTarget)) {
                    s_origCockpitBoardSwapReq = reinterpret_cast<SwapTeleportFn>(
                        trampoline.write_call<5>(callsite, &ShipSubSceneManager::Hook_CockpitBoardSwapReq));
                    m_status.cockpitBoardHooked = (s_origCockpitBoardSwapReq != nullptr);
                } else {
                    REX::ERROR("[Ship] Verification FAILED for UIMenuShipLoadToCockpit+0x211 at RVA 0x{:X}",
                        Engine::ToRva(callsite));
                }
            }

            // 2. TakeoffMenu_ExitShip_Travel (93836) + 0x01A6 -> SwapTeleportRequest (landed [X] Exit Ship)
            {
                const auto     callsite = REL::ID(Engine::IDs::TakeoffMenu_ExitShip_Travel).address() +
                                          static_cast<std::uintptr_t>(Engine::Offsets::kTakeoffExitSwapReqCall);
                std::uintptr_t actualTarget = 0u;
                if (Engine::VerifyCallRel32(callsite, expectedSwap, actualTarget)) {
                    s_origTakeoffExitSwapReq = reinterpret_cast<SwapTeleportFn>(
                        trampoline.write_call<5>(callsite, &ShipSubSceneManager::Hook_TakeoffExitSwapReq));
                    m_status.cockpitExitHooked = (s_origTakeoffExitSwapReq != nullptr);
                } else {
                    REX::ERROR("[Ship] Verification FAILED for TakeoffMenu_ExitShip_Travel+0x1A6 at RVA 0x{:X}",
                        Engine::ToRva(callsite));
                }
            }

            // 3. TakeoffMenu_BoardDocked (93838) + 0x0380 -> DoorTeleport (docked [X] Board)
            {
                const auto     expectedDoorTp = REL::ID(Engine::IDs::DoorTeleport).address();
                const auto     callsite = REL::ID(Engine::IDs::TakeoffMenu_BoardDocked).address() +
                                          static_cast<std::uintptr_t>(Engine::Offsets::kDockedBoardDoorTeleportCall);
                std::uintptr_t actualTarget = 0u;
                if (Engine::VerifyCallRel32(callsite, expectedDoorTp, actualTarget)) {
                    s_origDockedCockpitBoardDoorTeleport = reinterpret_cast<DoorTeleportFn>(
                        trampoline.write_call<5>(callsite, &ShipSubSceneManager::Hook_DockedCockpitBoardDoorTeleport));
                    m_status.dockedCockpitBoardHooked = (s_origDockedCockpitBoardDoorTeleport != nullptr);
                } else {
                    REX::ERROR("[Ship] Verification FAILED for TakeoffMenu_BoardDocked+0x380 at RVA 0x{:X}",
                        Engine::ToRva(callsite));
                }
            }
        }

        // 4. SwitchExteriorGrid (46038) + 0x00BF -> Spaceship_DetachInteriorCellByHandle (57118)
        if (m_status.subSceneHelpersVerified) {
            const auto     expectedDetach = REL::ID(Engine::IDs::Spaceship_DetachInteriorCellByHandle).address();
            const auto     callsite = REL::ID(Engine::IDs::SwitchExteriorGrid).address() +
                                      static_cast<std::uintptr_t>(Engine::Offsets::kSwitchExtDetachShipCellCall);
            std::uintptr_t actualTarget = 0u;
            if (Engine::VerifyCallRel32(callsite, expectedDetach, actualTarget)) {
                s_origSwitchExtDetachShipInterior = reinterpret_cast<DetachShipByHandleFn>(
                    trampoline.write_call<5>(callsite, &ShipSubSceneManager::Hook_SwitchExtDetachShipInterior));
                m_status.switchExtDetachHooked = (s_origSwitchExtDetachShipInterior != nullptr);
            } else {
                REX::ERROR("[Ship] Verification FAILED for SwitchExteriorGrid+0x00BF at RVA 0x{:X}",
                    Engine::ToRva(callsite));
            }
        }

        REX::INFO("[Ship] Hooks summary: helpers={} subScene={} cockpitBoard={} cockpitExit={} dockedCockpit={} extDetachDefer={}",
            m_status.helpersVerified,
            m_status.subSceneHelpersVerified,
            m_status.cockpitBoardHooked,
            m_status.cockpitExitHooked,
            m_status.dockedCockpitBoardHooked,
            m_status.switchExtDetachHooked);
    }

    ShipSubSceneManager::LiveLandedProbeContext ShipSubSceneManager::EvaluateLiveLandedProbe(
        ShipTransitionDirection            direction,
        RE::PlayerCharacter*               player,
        const Engine::DoorInfo*            doorInfo,
        const Engine::TeleportRequestView* directReq) const
    {
        LiveLandedProbeContext ctx{};
        const auto             cfg = ConfigManager::GetSingleton().Snapshot();
        const auto             ctrlHooks = ShipTransitionController::GetSingleton().GetHookStatus();

        LandedShipProbe probe{};
        probe.direction = direction;
        probe.coreHooksHealthy = ctrlHooks.CoreHooksHealthy();
        probe.shipHelpersVerified = m_status.helpersVerified;
        probe.exitForceLoadHooked = ctrlHooks.posPlayerForceLoadHooked;

        if (const auto* ui = RE::UI::GetSingleton(); ui) {
            probe.spaceshipEditorOpen = ui->IsMenuOpen("SpaceshipEditorMenu");
            probe.loadingMenuOpen = ui->IsMenuOpen("LoadingMenu");
            probe.faderMenuOpen = ui->IsMenuOpen("FaderMenu");
            probe.dialogueMenuOpen = ui->IsMenuOpen("DialogueMenu");
        }
        probe.loadingScreenActive = (Engine::ReadGlobalLoadingScreenActive() != 0u);

        probe.playerInSpaceCombat = Engine::IsPlayerInSpaceCombatSafe();
        probe.playerDead = player ? player->IsDead() : true;
        probe.playerInCombat = Engine::IsPlayerInCombat(player);
        probe.playerInDialogue = Engine::IsPlayerInDialogue();

        const auto* playerCell = player ? player->parentCell : nullptr;
        const auto  playerCellKind = Engine::ClassifyInteriorCell(playerCell);
        probe.playerInExterior = (playerCellKind == InteriorCellKind::kNotInterior);
        probe.playerInSpaceshipInterior = (playerCellKind == InteriorCellKind::kSpaceshipInterior);

        if (doorInfo) {
            probe.doorLocked = doorInfo->isLocked;
            probe.hasTransitionCell = (doorInfo->transitionCell != nullptr);
            probe.hasNativeNoFade = ((doorInfo->flags & Engine::kTeleportFlagNoFade) != 0u);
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
        if (m_status.helpersVerified) {
            if (shipInteriorCell) {
                shipHandle = Engine::LookupSpaceshipHandleByCellPtr(shipInteriorCell);
                if (shipHandle != 0u) {
                    shipRefStrong = Engine::ResolveLinkedDoor(shipHandle);
                    shipRef = shipRefStrong.get();
                }
            }
            if (!shipRef && player &&
                (direction == ShipTransitionDirection::kExitDoor || direction == ShipTransitionDirection::kExitCockpit)) {
                shipRef = Engine::GetActorSpaceshipRef(player, true);
            }
        }
        ctx.shipHandle = shipHandle;

        Engine::ScopedRefrPtr homeShip = (m_status.helpersVerified && player)
                                             ? Engine::GetPlayerHomeShipSafe(player)
                                             : Engine::ScopedRefrPtr{};
        RE::TESWorldSpace*    shipWs = nullptr;

        probe.shipRefValid = (shipRef != nullptr &&
                              Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(shipRef), sizeof(RE::TESObjectREFR)));
        if (probe.shipRefValid) {
            ctx.shipFormId = shipRef->GetFormID();
            probe.shipDisabledOrDeleted = (shipRef->IsDisabled() || shipRef->IsDeleted());
            probe.shipHas3D = static_cast<bool>(shipRef->Get3D(false));
            probe.shipIsPlayerHomeShip = (homeShip && homeShip.get() == shipRef);
            probe.shipInSpace = Engine::IsRefInSpace(shipRef, true);
            probe.shipDocked = Engine::IsSpaceshipRefDocked(shipRef);
            probe.shipIsLanded = Engine::IsSpaceshipRefLanded(shipRef);
            probe.shipIsInExterior = (shipInteriorCell != nullptr) && Engine::IsShipInExteriorByCell(shipInteriorCell);

            const auto* shipParentCell = shipRef->parentCell;
            probe.shipParentCellExteriorAttached =
                (shipParentCell != nullptr &&
                 Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(shipParentCell), sizeof(RE::TESObjectCELL)) &&
                 !shipParentCell->IsInterior() &&
                 Engine::ReadCellStateByteSafe(shipParentCell) == 0x0Au);

            shipWs = Engine::GetRefParentWorldSpaceSafe(shipRef);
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
                    targetPos = doorInfo ? TransformShipLocalExitPos(shipRef, doorInfo->destPos) : shipRef->GetPosition();
                }
            }
            ctx.resolvedWs = targetWs;
            ctx.resolvedPos = targetPos;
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
        const auto             cfg = ConfigManager::GetSingleton().Snapshot();
        const auto             ctrlHooks = ShipTransitionController::GetSingleton().GetHookStatus();

        DockedShipProbe probe{};
        probe.direction = direction;
        probe.coreHooksHealthy = ctrlHooks.CoreHooksHealthy();
        probe.shipHelpersVerified = m_status.helpersVerified;
        probe.cockpitBoardHooked = m_status.cockpitBoardHooked;
        probe.dockedCockpitBoardHooked = m_status.dockedCockpitBoardHooked;

        if (const auto* ui = RE::UI::GetSingleton(); ui) {
            probe.spaceshipEditorOpen = ui->IsMenuOpen("SpaceshipEditorMenu");
            probe.loadingMenuOpen = ui->IsMenuOpen("LoadingMenu");
            probe.faderMenuOpen = ui->IsMenuOpen("FaderMenu");
            probe.dialogueMenuOpen = ui->IsMenuOpen("DialogueMenu");
        }
        probe.loadingScreenActive = (Engine::ReadGlobalLoadingScreenActive() != 0u);

        probe.playerInSpaceCombat = Engine::IsPlayerInSpaceCombatSafe();
        probe.playerDead = player ? player->IsDead() : true;
        probe.playerInDialogue = Engine::IsPlayerInDialogue();

        const auto* sourceCell = player ? player->parentCell : nullptr;
        const auto* destCell = doorInfo ? doorInfo->destCell : (directReq ? directReq->interiorCell : nullptr);
        const auto  sourceKind = Engine::ClassifyInteriorCell(sourceCell);
        const auto  destKind = Engine::ClassifyInteriorCell(destCell);
        auto        isAllowedKind = [](InteriorCellKind k) noexcept {
            return k == InteriorCellKind::kSpaceshipInterior || k == InteriorCellKind::kStandardInterior;
        };

        probe.sourceCellValid = (sourceCell != nullptr);
        probe.destCellValid = (destCell != nullptr);
        probe.sourceCellAllowedKind = isAllowedKind(sourceKind);
        probe.destCellAllowedKind = isAllowedKind(destKind);
        probe.destIsExterior = doorInfo ? doorInfo->isExteriorDest : (directReq ? (directReq->worldSpace != nullptr) : true);
        probe.sameCell = (sourceCell != nullptr && sourceCell == destCell);

        ctx.sourceCellFormId = sourceCell ? sourceCell->GetFormID() : 0u;
        ctx.destCellFormId = destCell ? destCell->GetFormID() : 0u;

        if (doorInfo) {
            probe.doorLocked = doorInfo->isLocked;
            probe.hasTransitionCell = (doorInfo->transitionCell != nullptr);
            probe.hasNativeNoFade = ((doorInfo->flags & Engine::kTeleportFlagNoFade) != 0u);
        }
        if (directReq) {
            probe.hasTargetFurnHandle = (directReq->targetFurnHandle != 0u);
        }

        Engine::ScopedRefrPtr homeShip = (m_status.helpersVerified && player)
                                             ? Engine::GetPlayerHomeShipSafe(player)
                                             : Engine::ScopedRefrPtr{};
        probe.homeShipValid = (homeShip &&
                               Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(homeShip.get()), sizeof(RE::TESObjectREFR)));
        if (probe.homeShipValid) {
            auto* const hs = homeShip.get();
            ctx.homeShipFormId = hs->GetFormID();
            probe.homeShipDisabledOrDeleted = (hs->IsDisabled() || hs->IsDeleted());
            probe.homeShipHas3D = static_cast<bool>(hs->Get3D(false));
            probe.homeShipLanded = Engine::IsSpaceshipRefLanded(hs);
            probe.homeShipInSpace = Engine::IsRefInSpace(hs, true);
            probe.homeShipDocked = Engine::IsSpaceshipRefDocked(hs);
        }

        RE::NiPointer<RE::TESObjectREFR> srcShipStrong;
        RE::TESObjectREFR*               srcShip = nullptr;
        RE::NiPointer<RE::TESObjectREFR> dstShipStrong;
        RE::TESObjectREFR*               dstShip = nullptr;
        if (m_status.helpersVerified) {
            if (sourceCell) {
                if (const std::uint32_t h = Engine::LookupSpaceshipHandleByCellPtr(sourceCell); h != 0u) {
                    srcShipStrong = Engine::ResolveLinkedDoor(h);
                    srcShip = srcShipStrong.get();
                }
            }
            if (!srcShip && player) {
                srcShip = Engine::GetActorSpaceshipRef(player, true);
            }
            if (destCell) {
                if (const std::uint32_t h = Engine::LookupSpaceshipHandleByCellPtr(destCell); h != 0u) {
                    dstShipStrong = Engine::ResolveLinkedDoor(h);
                    dstShip = dstShipStrong.get();
                }
            }
            if (!dstShip && doorInfo && doorInfo->linkedDoorHandle != 0u) {
                if (auto linkedRef = Engine::ResolveLinkedDoor(doorInfo->linkedDoorHandle); linkedRef) {
                    dstShip = Engine::GetActorSpaceshipRef(linkedRef.get(), true);
                }
            }
        }

        probe.sourceIsHomeShip = (probe.homeShipValid && srcShip == homeShip.get());
        probe.destIsHomeShip = (probe.homeShipValid && dstShip == homeShip.get());

        const bool isBoard =
            direction == ShipTransitionDirection::kDockedBoardDoor ||
            direction == ShipTransitionDirection::kDockedBoardCockpit;
        RE::TESObjectREFR* const partnerShip = isBoard ? dstShip : srcShip;
        probe.partnerShipValid =
            (partnerShip != nullptr &&
             partnerShip != homeShip.get() &&
             Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(partnerShip), sizeof(RE::TESObjectREFR)));
        if (probe.partnerShipValid) {
            ctx.partnerShipFormId = partnerShip->GetFormID();
        }

        if (probe.homeShipValid && probe.partnerShipValid) {
            auto* const fwdPartner = Engine::GetDockedPartnerShipRef(homeShip.get());
            auto* const revPartner = Engine::GetDockedPartnerShipRef(partnerShip);
            probe.dockedPartnerMatches = (fwdPartner == partnerShip) || (revPartner == homeShip.get());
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

        // Case 1: Landed home ship BoardDoor (Exterior -> SpaceshipInterior)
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
            out.shipCellFormId = ctx.shipCellFormId;
            return out;
        }

        // Case 2: Landed home ship ExitDoor (SpaceshipInterior -> Exterior / SpaceshipExterior)
        if (playerKind == InteriorCellKind::kSpaceshipInterior && info.isExteriorDest) {
            out.isShipCandidate = true;
            out.direction = ShipTransitionDirection::kExitDoor;
            const auto ctx = EvaluateLiveLandedProbe(out.direction, player, &info, nullptr);
            out.eligible = ctx.result.eligible;
            out.rejectReason = ctx.result.reason;
            out.shipHandle = ctx.shipHandle;
            out.shipFormId = ctx.shipFormId;
            out.shipCellFormId = ctx.shipCellFormId;
            out.resolvedWs = ctx.resolvedWs;
            out.resolvedPos = ctx.resolvedPos;
            return out;
        }

        // Case 3: Docked in-space ship / starstation boarding & return (Interior <-> Interior)
        if (!info.isExteriorDest &&
            (playerKind == InteriorCellKind::kSpaceshipInterior || playerKind == InteriorCellKind::kStandardInterior) &&
            (info.destCellKind == InteriorCellKind::kSpaceshipInterior || info.destCellKind == InteriorCellKind::kStandardInterior) &&
            m_status.helpersVerified) {
            auto homeShip = Engine::GetPlayerHomeShipSafe(player);
            if (homeShip && !Engine::IsSpaceshipRefLanded(homeShip.get()) &&
                Engine::IsSpaceshipRefDocked(homeShip.get()) && Engine::IsRefInSpace(homeShip.get(), true)) {
                // Determine whether player is currently inside home ship or docked partner.
                RE::NiPointer<RE::TESObjectREFR> srcShipStrong;
                RE::TESObjectREFR*               srcShip = nullptr;
                if (const std::uint32_t h = Engine::LookupSpaceshipHandleByCellPtr(player->parentCell); h != 0u) {
                    srcShipStrong = Engine::ResolveLinkedDoor(h);
                    srcShip = srcShipStrong.get();
                }
                if (!srcShip) {
                    srcShip = Engine::GetActorSpaceshipRef(player, true);
                }

                const ShipTransitionDirection dir =
                    (srcShip == homeShip.get())
                        ? ShipTransitionDirection::kDockedBoardDoor
                        : ShipTransitionDirection::kDockedReturnDoor;
                out.isShipCandidate = true;
                out.isDocked = true;
                out.direction = dir;
                const auto ctx = EvaluateLiveDockedProbe(dir, player, &info, nullptr);
                out.eligible = ctx.result.eligible;
                out.rejectReason = ctx.result.reason;
                out.shipFormId = ctx.homeShipFormId;
                out.shipCellFormId = ctx.destCellFormId;
                return out;
            }
        }

        return out;
    }

    ShipSubSceneManager::ShipWalkThroughContext ShipSubSceneManager::EvaluateWalkThroughForDoor(
        const Engine::DoorInfo& info,
        RE::PlayerCharacter*    player) const
    {
        ShipWalkThroughContext out{};
        const auto             cfg = ConfigManager::GetSingleton().Snapshot();
        const auto             doorEval = EvaluateDoorTransition(info, player);
        if (!doorEval.isShipCandidate || doorEval.isDocked) {
            out.rejectReason = ShipWalkThroughRejectReason::kBaseShipTransitionIneligible;
            return out;
        }

        const bool isBoard = (doorEval.direction == ShipTransitionDirection::kBoardDoor);
        const bool isExit = (doorEval.direction == ShipTransitionDirection::kExitDoor);
        out.isBoard = isBoard;
        out.isExit = isExit;
        out.shipHandle = doorEval.shipHandle;
        out.shipFormId = doorEval.shipFormId;
        out.shipCellFormId = doorEval.shipCellFormId;
        out.resolvedWs = doorEval.resolvedWs;

        if (info.linkedDoorHandle != 0u) {
            if (auto linkedRef = Engine::ResolveLinkedDoor(info.linkedDoorHandle); linkedRef) {
                out.linkedDoorFormId = linkedRef->GetFormID();
                if (const auto base = linkedRef->GetBaseObject(); base) {
                    out.linkedDoorBaseFormId = base->GetFormID();
                }
            }
        }

        const bool subMounted =
            isBoard && info.destCell != nullptr && Engine::CellHasMountedSubScene(info.destCell);

        ShipWalkThroughEligibilityInput wtIn{};
        wtIn.direction = doorEval.direction;
        wtIn.pluginEnabled = cfg.enabled;
        wtIn.baseShipEligible = doorEval.eligible;
        wtIn.subSceneHelpersVerified = m_status.subSceneHelpersVerified;
        wtIn.shipSubSceneAlreadyMounted = subMounted;
        wtIn.doorABaseFormId = info.baseFormId;
        wtIn.doorBBaseFormId = out.linkedDoorBaseFormId;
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
        if (!m_status.subSceneHelpersVerified || shipHandle == 0u || !shipInteriorCell) {
            return false;
        }

        const std::uint32_t cellId = shipInteriorCell->GetFormID();
        {
            std::uint32_t existingHandle = 0u;
            {
                std::scoped_lock lock{ m_managedMutex };
                existingHandle = m_managedShipHandle;
            }
            if (existingHandle != 0u && existingHandle != shipHandle) {
                (void)DetachManagedSubSceneIfNeeded("superseded by another ship bay");
            }
        }

        if (Engine::CellHasMountedSubScene(shipInteriorCell)) {
            ManagedSubSceneMode prevMode = ManagedSubSceneMode::kNone;
            bool                promoted = false;
            {
                std::scoped_lock lock{ m_managedMutex };
                if (m_managedShipHandle == shipHandle) {
                    prevMode = m_managedMode;
                    promoted = (prevMode != ManagedSubSceneMode::kPreMountedForBoard);
                    m_managedMode = ManagedSubSceneMode::kPreMountedForBoard;
                    m_managedApproachKind = ShipApproachPreMountKind::kNone;
                    m_managedShipFormId = shipFormId;
                    m_managedShipCellFormId = cellId;
                    m_managedApproachDoorFormId = 0u;
                    m_managedMountedMs = Engine::NowMs();
                }
            }
            if (promoted) {
                REX::INFO("[Ship] Bay PROMOTE_PREMOUNT prevMode={} ship=0x{:08X} cell=0x{:08X}",
                    ManagedModeName(prevMode), shipFormId, cellId);
            } else {
                REX::INFO("[Ship] Bay PREMOUNT_REUSE ship=0x{:08X} cell=0x{:08X}", shipFormId, cellId);
            }
            return true;
        }

        const auto          cfg = ConfigManager::GetSingleton().Snapshot().ship;
        const std::uint64_t availMB = Engine::QueryAvailablePhysicalMemoryMB();
        if (cfg.preMountMinFreeMB > 0u && availMB < cfg.preMountMinFreeMB) {
            REX::INFO("[Ship] Bay PREMOUNT_SKIP_RAM ship=0x{:08X} freeMB={} < minMB={}", shipFormId, availMB, cfg.preMountMinFreeMB);
            return false;
        }

        auto shipStrong = Engine::ResolveLinkedDoor(shipHandle);
        if (!shipStrong || shipStrong->IsDisabled() || shipStrong->IsDeleted() ||
            !static_cast<bool>(shipStrong->Get3D(false)) ||
            !Engine::IsSpaceshipRefLanded(shipStrong.get()) ||
            Engine::IsSpaceshipRefDocked(shipStrong.get()) ||
            Engine::IsRefInSpace(shipStrong.get(), true)) {
            return false;
        }

        const double t0 = Engine::NowMs();
        if (!Engine::AttachSpaceshipInteriorCell(shipStrong.get())) {
            return false;
        }
        const double attachMs = Engine::NowMs() - t0;
        const bool   mountedNow = Engine::CellHasMountedSubScene(shipInteriorCell);

        {
            std::scoped_lock lock{ m_managedMutex };
            m_managedMode = ManagedSubSceneMode::kPreMountedForBoard;
            m_managedApproachKind = ShipApproachPreMountKind::kNone;
            m_managedShipHandle = shipHandle;
            m_managedShipFormId = shipFormId;
            m_managedShipCellFormId = cellId;
            m_managedApproachDoorFormId = 0u;
            m_managedMountedMs = Engine::NowMs();
        }
        REX::INFO("[Ship] Bay PREMOUNT_OK ship=0x{:08X} cell=0x{:08X} attachMs={:.2f} mountedNow={} freeMB={}",
            shipFormId, cellId, attachMs, mountedNow, availMB);
        return true;
    }

    bool ShipSubSceneManager::TryPreMountForBayWalkThrough(
        std::uint32_t      shipHandle,
        std::uint32_t      shipFormId,
        RE::TESObjectCELL* shipInteriorCell)
    {
        return PromoteOrPreMountForBayHold(shipHandle, shipFormId, shipInteriorCell);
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
            const auto  cfg = ConfigManager::GetSingleton().Snapshot();
            auto* const main = RE::Main::GetSingleton();
            auto* const player = RE::PlayerCharacter::GetSingleton();
            const auto* ui = RE::UI::GetSingleton();

            const bool blockingUi =
                !main || main->quitGame || main->resetGame || main->isGameMenuPaused ||
                Engine::ReadGlobalLoadingScreenActive() != 0u ||
                (ui && (ui->IsMenuOpen("SpaceshipEditorMenu") ||
                        ui->IsMenuOpen("LoadingMenu") ||
                        ui->IsMenuOpen("FaderMenu") ||
                        ui->IsMenuOpen("DialogueMenu") ||
                        ui->IsMenuOpen("MainMenu")));

            const bool combatOrBusy =
                !player || player->IsDead() || !player->parentCell ||
                Engine::IsPlayerInCombat(player) ||
                Engine::IsPlayerInDialogue() ||
                (m_status.helpersVerified && Engine::IsPlayerInSpaceCombatSafe());

            if (cfg.enabled && cfg.ship.landedEnabled &&
                !blockingUi && !combatOrBusy &&
                Engine::ClassifyInteriorCell(player->parentCell) == InteriorCellKind::kNotInterior &&
                player->parentCell->GetFormID() != curCellId) {
                auto* const playerWs = player->parentCell->cellWorldspace;
                auto* const doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorFormId);
                auto        homeShip = m_status.helpersVerified ? Engine::GetPlayerHomeShipSafe(player) : Engine::ScopedRefrPtr{};
                const auto  doorBase = doorRef ? doorRef->GetBaseObject() : RE::NiPointer<RE::TESBoundObject>{};

                const bool isWalkInBay =
                    doorBase && cfg.ship.horizontalBayWalkThrough && cfg.ship.horizontalBayApproachPreMount &&
                    IsOpenableHorizontalShipDoor(doorBase->GetFormID());

                const bool shipAndDoorOk =
                    playerWs != nullptr &&
                    isWalkInBay &&
                    doorRef != nullptr && !doorRef->IsDisabled() && !doorRef->IsDeleted() &&
                    homeShip && homeShip->GetFormID() == curShipId &&
                    !homeShip->IsDisabled() && !homeShip->IsDeleted() &&
                    static_cast<bool>(homeShip->Get3D(false)) &&
                    Engine::IsSpaceshipRefLanded(homeShip.get()) &&
                    !Engine::IsSpaceshipRefDocked(homeShip.get()) &&
                    !Engine::IsRefInSpace(homeShip.get(), true) &&
                    Engine::GetRefParentWorldSpaceSafe(homeShip.get()) == playerWs;

                if (shipAndDoorOk) {
                    const float distMeters = Dist3DSafe(player->GetPosition(), doorRef->GetPosition());
                    if (distMeters >= 0.0f && distMeters <= cfg.ship.approachPreMountRadiusMeters) {
                        bool demoted = false;
                        {
                            std::scoped_lock lock{ m_managedMutex };
                            if (m_managedShipHandle == curHandle &&
                                (m_managedMode == ManagedSubSceneMode::kPreMountedForBoard ||
                                 m_managedMode == ManagedSubSceneMode::kRetainedForReturnBay)) {
                                ClearDeferExitTrackingLocked();
                                m_managedMode = ManagedSubSceneMode::kApproachLandedHorizontalBay;
                                m_managedApproachKind = ShipApproachPreMountKind::kLandedHorizontalBay;
                                m_managedApproachDoorFormId = doorFormId;
                                m_managedMountedMs = Engine::NowMs();
                                demoted = true;
                            }
                        }
                        if (demoted) {
                            m_cachedLandedDoorShipId = curShipId;
                            m_cachedLandedDoorCellId = homeShip->parentCell ? homeShip->parentCell->GetFormID() : 0u;
                            m_cachedLandedDoorFormId = doorFormId;
                            REX::INFO("[Ship] DEMOTE_TO_APPROACH prevMode={} ship=0x{:08X} cell=0x{:08X} door=0x{:08X} dist={:.1f}m reason='{}'",
                                ManagedModeName(curMode), curShipId, curCellId, doorFormId, distMeters, reason ? reason : "");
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
        if (!m_status.switchExtDetachHooked || shipHandle == 0u || shipCellFormId == 0u) {
            return;
        }
        std::scoped_lock lock{ m_managedMutex };
        m_deferExitDetachActive = true;
        m_deferExitDetachShipHandle = shipHandle;
        m_deferExitDetachShipFormId = shipFormId;
        m_deferExitDetachCellFormId = shipCellFormId;
        m_deferExitDetachArmedMs = Engine::NowMs();
        m_exitReturnRetainedLast = false;
        m_exitReturnRetainedShipFormId = 0u;
        m_exitReturnRetainedCellFormId = 0u;
    }

    bool ShipSubSceneManager::ConsumeExitReturnBayRetained(
        std::uint32_t& outShipFormId,
        std::uint32_t& outShipCellFormId) noexcept
    {
        std::scoped_lock lock{ m_managedMutex };
        outShipFormId = m_exitReturnRetainedShipFormId;
        outShipCellFormId = m_exitReturnRetainedCellFormId;
        const bool retained = m_exitReturnRetainedLast;
        m_exitReturnRetainedLast = false;
        m_exitReturnRetainedShipFormId = 0u;
        m_exitReturnRetainedCellFormId = 0u;
        m_deferExitDetachActive = false;
        return retained;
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
        if (IsApproachPreMountMode(prevMode)) {
            REX::INFO("[Ship] Approach ownership handed to engine kind={} ship=0x{:08X} cell=0x{:08X}",
                ToString(prevKind), shipId, shipCellFormId);
        } else {
            REX::INFO("[Ship] Bay pre-mount ownership handed to engine ship=0x{:08X} cell=0x{:08X}",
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
        m_exitReturnRetainedShipFormId = 0u;
        m_exitReturnRetainedCellFormId = 0u;
    }

    bool ShipSubSceneManager::DetachManagedSubSceneIfNeeded(const char* reason)
    {
        std::uint32_t       handle = 0u;
        std::uint32_t       shipId = 0u;
        std::uint32_t       cellId = 0u;
        ManagedSubSceneMode prevMode = ManagedSubSceneMode::kNone;
        {
            std::scoped_lock lock{ m_managedMutex };
            ClearDeferExitTrackingLocked();
            if (m_managedShipHandle == 0u) {
                return false;
            }
            handle = m_managedShipHandle;
            shipId = m_managedShipFormId;
            cellId = m_managedShipCellFormId;
            prevMode = m_managedMode;
            ClearManagedTrackingLocked();
        }

        // CRITICAL INVARIANT: Never detach a ship interior while the player is standing inside it!
        if (auto* const player = RE::PlayerCharacter::GetSingleton();
            player && player->parentCell && player->parentCell->GetFormID() == cellId) {
            REX::INFO("[Ship] DETACH_SKIPPED_PLAYER_INSIDE ship=0x{:08X} cell=0x{:08X} reason='{}'",
                shipId, cellId, reason ? reason : "unknown");
            return false;
        }

        const double t0 = Engine::NowMs();
        const bool   ok = Engine::DetachSpaceshipInteriorCellByHandle(handle);
        const double dt = Engine::NowMs() - t0;
        REX::INFO("[Ship] DETACH_MANAGED mode={} ship=0x{:08X} cell=0x{:08X} ok={} ms={:.2f} reason='{}'",
            ManagedModeName(prevMode), shipId, cellId, ok, dt, reason ? reason : "");
        return ok;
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

    void ShipSubSceneManager::ArmForDoorTransition(ArmedKind kind, double nowMs) noexcept
    {
        m_armedMs.store(nowMs, std::memory_order_relaxed);
        m_armedKind.store(kind, std::memory_order_release);
        switch (kind) {
        case ArmedKind::kLandedDoorBoard:
        case ArmedKind::kLandedCockpitBoard:
            break;
        case ArmedKind::kLandedDoorExit:
        case ArmedKind::kLandedCockpitExit:
            break;
        case ArmedKind::kDockedDoorBoard:
        case ArmedKind::kDockedCockpitBoard:
            break;
        case ArmedKind::kDockedDoorReturn:
        case ArmedKind::kDockedCockpitReturn:
            break;
        case ArmedKind::kNone:
            break;
        }
    }

    bool ShipSubSceneManager::ConsumeArmedForPositionPlayer(ArmedKind& outKind) noexcept
    {
        outKind = m_armedKind.exchange(ArmedKind::kNone, std::memory_order_acq_rel);
        m_armedMs.store(0.0, std::memory_order_relaxed);
        return outKind != ArmedKind::kNone;
    }

    bool ShipSubSceneManager::IsScopedDockedCockpitActive(
        std::uint32_t& outDoorId,
        bool&          outPreserveAutosave) const noexcept
    {
        outDoorId = m_scopedDockedCockpitDoorId;
        outPreserveAutosave = m_scopedDockedCockpitPreserveAutosave;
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
        m_cachedLandedDoorShipId = 0u;
        m_cachedLandedDoorCellId = 0u;
        m_cachedLandedDoorFormId = 0u;
        m_cachedLandedDoorScanMs = 0.0;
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
            REX::INFO("[Ship] Cleared managed tracking on cell eviction cell=0x{:08X} reason='{}'",
                cellFormId, reason ? reason : "");
            ClearManagedTrackingLocked();
        }
        if (m_deferExitDetachCellFormId == cellFormId) {
            ClearDeferExitTrackingLocked();
        }
    }

    void ShipSubSceneManager::OnPreSave(double nowMs, const char* reason)
    {
        m_lastPreSaveMs = nowMs;
        (void)DetachManagedSubSceneIfNeeded(reason ? reason : "pre-save");
    }

    void ShipSubSceneManager::OnWorldTeardown(double nowMs, const char* reason)
    {
        m_lastWorldTeardownMs = nowMs;
        m_armedKind.store(ArmedKind::kNone, std::memory_order_release);
        m_armedMs.store(0.0, std::memory_order_relaxed);
        m_cachedLandedDoorFormId = 0u;
        m_cachedDockedDoorFormId = 0u;

        bool hadManaged = false;
        {
            std::scoped_lock lock{ m_managedMutex };
            hadManaged = (m_managedShipHandle != 0u || m_deferExitDetachActive);
            ClearManagedTrackingLocked();
            ClearDeferExitTrackingLocked();
        }
        if (hadManaged) {
            REX::INFO("[Ship] Cleared managed tracking on world teardown (no detach) reason='{}'",
                reason ? reason : "");
        }
    }

    void ShipSubSceneManager::OnFrame(double nowMs, bool walkThroughBusy)
    {
        // Work a transition leaves for later shows as a long frame right after it, which totalMs does not include.
        if (m_settlingFrames > 0) {
            m_settlingLongestMs = (std::max)(m_settlingLongestMs, nowMs - m_settlingLastMs);
            m_settlingLastMs = nowMs;
            if (--m_settlingFrames == 0) {
                REX::INFO("[Ship] Transition #{} SETTLED longestFrameMs={:.2f}", m_completedCount.load(), m_settlingLongestMs);
            }
        }

        // Expire stale armed transition (> 2.5 s without PositionPlayer)
        if (m_armedKind.load(std::memory_order_acquire) != ArmedKind::kNone) {
            const double armedAt = m_armedMs.load(std::memory_order_relaxed);
            if (armedAt > 0.0 && (nowMs - armedAt) > 2500.0) {
                m_armedKind.store(ArmedKind::kNone, std::memory_order_release);
                m_armedMs.store(0.0, std::memory_order_relaxed);
                if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() != 0u) {
                    Engine::WriteGlobalSkipLoadingScreen(0u);
                }
            }
        }

        // Expire stale deferred exit detach (> 4 s)
        {
            std::scoped_lock lock{ m_managedMutex };
            if (m_deferExitDetachActive && (nowMs - m_deferExitDetachArmedMs) > 4000.0) {
                ClearDeferExitTrackingLocked();
            }
        }

        ServiceApproachPreMount(nowMs, walkThroughBusy);
    }

    void ShipSubSceneManager::ServiceApproachPreMount(double nowMs, bool walkThroughBusy)
    {
        if ((nowMs - m_lastApproachEvalMs) < 100.0) {
            return;
        }
        m_lastApproachEvalMs = nowMs;

        const auto  cfg = ConfigManager::GetSingleton().Snapshot();
        auto* const player = RE::PlayerCharacter::GetSingleton();
        auto* const main = RE::Main::GetSingleton();
        const auto* ui = RE::UI::GetSingleton();

        // Never call DetachInteriorCellByHandle during MainMenu / quit / reset teardown!
        if (!main || main->quitGame || main->resetGame || (ui && ui->IsMenuOpen("MainMenu"))) {
            std::scoped_lock lock{ m_managedMutex };
            ClearManagedTrackingLocked();
            ClearDeferExitTrackingLocked();
            return;
        }
        if (ui && ui->IsMenuOpen("LoadingMenu") &&
            ShipTransitionController::GetSingleton().IsPositionPlayerInFlight()) {
            return;
        }

        bool blockingUi = (main->isGameMenuPaused || Engine::ReadGlobalLoadingScreenActive() != 0u);
        if (ui) {
            blockingUi = blockingUi ||
                         ui->IsMenuOpen("SpaceshipEditorMenu") ||
                         ui->IsMenuOpen("LoadingMenu") ||
                         ui->IsMenuOpen("FaderMenu") ||
                         ui->IsMenuOpen("DialogueMenu");
        }
        const bool inSpaceCombat = m_status.helpersVerified && Engine::IsPlayerInSpaceCombatSafe();

        // 1. Service active approach pre-mount lifecycle & hysteresis first.
        ManagedSubSceneMode      curMode = ManagedSubSceneMode::kNone;
        ShipApproachPreMountKind curKind = ShipApproachPreMountKind::kNone;
        std::uint32_t            curShipId = 0u;
        std::uint32_t            curCellId = 0u;
        std::uint32_t            curDoorId = 0u;
        double                   curMountedMs = 0.0;
        {
            std::scoped_lock lock{ m_managedMutex };
            curMode = m_managedMode;
            curKind = m_managedApproachKind;
            curShipId = m_managedShipFormId;
            curCellId = m_managedShipCellFormId;
            curDoorId = m_managedApproachDoorFormId;
            curMountedMs = m_managedMountedMs;
        }

        if (IsApproachPreMountMode(curMode)) {
            const bool playerInsideManaged =
                (player != nullptr && player->parentCell != nullptr && player->parentCell->GetFormID() == curCellId);
            if (playerInsideManaged) {
                OnShipBoardCommitComplete(curCellId);
                return;
            }
            // The player may be about to walk into the interior that is loaded ahead.
            if (walkThroughBusy) {
                return;
            }

            const bool isLandedApproach =
                (curKind == ShipApproachPreMountKind::kLandedVerticalBay ||
                 curKind == ShipApproachPreMountKind::kLandedHorizontalBay);
            const bool featureEnabled =
                cfg.enabled &&
                ((curKind == ShipApproachPreMountKind::kLandedVerticalBay)
                     ? (cfg.ship.landedEnabled && cfg.ship.verticalBayApproachPreMount)
                     : ((curKind == ShipApproachPreMountKind::kLandedHorizontalBay)
                            ? (cfg.ship.landedEnabled && cfg.ship.horizontalBayWalkThrough && cfg.ship.horizontalBayApproachPreMount)
                            : (cfg.ship.dockedEnabled && cfg.ship.dockedApproachPreMount)));

            bool  stillValidState = false;
            float distMeters = 9999.0f;
            if (player && player->parentCell && m_status.helpersVerified) {
                const auto playerPos = player->GetPosition();
                auto       homeShip = Engine::GetPlayerHomeShipSafe(player);
                if (isLandedApproach) {
                    const auto  curPlayerKind = Engine::ClassifyInteriorCell(player->parentCell);
                    auto* const curWs = (curPlayerKind == InteriorCellKind::kNotInterior) ? player->parentCell->cellWorldspace : nullptr;
                    if (curWs != nullptr && homeShip &&
                        homeShip->GetFormID() == curShipId &&
                        !homeShip->IsDisabled() && !homeShip->IsDeleted() &&
                        static_cast<bool>(homeShip->Get3D(false)) &&
                        Engine::IsSpaceshipRefLanded(homeShip.get()) &&
                        !Engine::IsSpaceshipRefDocked(homeShip.get()) &&
                        !Engine::IsRefInSpace(homeShip.get(), true) &&
                        Engine::GetRefParentWorldSpaceSafe(homeShip.get()) == curWs) {
                        if (auto* doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(curDoorId);
                            doorRef && !doorRef->IsDisabled() && !doorRef->IsDeleted()) {
                            stillValidState = true;
                            distMeters = Dist3DSafe(playerPos, doorRef->GetPosition());
                        }
                    }
                } else if (homeShip && !homeShip->IsDisabled() && !homeShip->IsDeleted() &&
                           static_cast<bool>(homeShip->Get3D(false)) &&
                           !Engine::IsSpaceshipRefLanded(homeShip.get()) &&
                           Engine::IsSpaceshipRefDocked(homeShip.get()) &&
                           Engine::IsRefInSpace(homeShip.get(), true)) {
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
                            distMeters = Dist3DSafe(playerPos, doorRef->GetPosition());
                        }
                    }
                }
            }

            if (ShouldCancelShipApproachPreMount(
                    curKind, featureEnabled, stillValidState, blockingUi, inSpaceCombat, false, distMeters, cfg.ship)) {
                const bool onlyWalkedAway = featureEnabled && stillValidState && !blockingUi && !inSpaceCombat;
                if (ShouldWaitForMountBeforeDetach(
                        onlyWalkedAway,
                        Engine::CellHasMountedSubScene(RE::TESForm::LookupByID<RE::TESObjectCELL>(curCellId)),
                        nowMs - curMountedMs)) {
                    return;
                }
                (void)DetachManagedSubSceneIfNeeded(
                    !stillValidState ? "approach ship state changed"
                                     : (blockingUi ? "approach blocking UI"
                                                   : (inSpaceCombat ? "approach space combat" : "approach walk-away")));
            }
            return;
        }

        // 2. Do not mount a new approach target while another managed sub-scene, walk-through, or cooldown is active.
        if (HasAnyManagedSubScene() || walkThroughBusy || !cfg.enabled ||
            !m_status.helpersVerified || !m_status.subSceneHelpersVerified ||
            blockingUi || inSpaceCombat || !player || !player->parentCell || player->IsDead()) {
            return;
        }
        if ((nowMs - m_lastPreSaveMs) < 1000.0 ||
            (nowMs - m_lastWorldTeardownMs) < 1500.0 ||
            (nowMs - m_lastPositionPlayerEndMs) < 500.0) {
            return;
        }

        const auto ctrlHooks = ShipTransitionController::GetSingleton().GetHookStatus();
        if (!ctrlHooks.CoreHooksHealthy() || !ctrlHooks.saveInternalHooked) {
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
            in.pluginEnabled = cfg.enabled;
            in.coreHooksHealthy = ctrlHooks.CoreHooksHealthy();
            in.shipHelpersVerified = m_status.helpersVerified;
            in.subSceneHelpersVerified = m_status.subSceneHelpersVerified;
            in.saveInternalHooked = ctrlHooks.saveInternalHooked;
            in.blockingUiOpen = blockingUi;
            in.playerBusy = Engine::IsPlayerInCombat(player) || Engine::IsPlayerInDialogue();
            in.playerInSpaceCombat = inSpaceCombat;
            in.shipStateValid = true;
            in.doorBaseFormId = doorInfo.baseFormId;
            in.doorLocked = doorInfo.isLocked;
            in.destIsSpaceshipInterior = (doorInfo.destCellKind == InteriorCellKind::kSpaceshipInterior);
            in.destAlreadyMounted = Engine::CellHasMountedSubScene(doorInfo.destCell);
            in.distMeters = distMeters;
            in.availPhysMB = Engine::QueryAvailablePhysicalMemoryMB();

            const auto res = EvaluateShipApproachPreMount(in, cfg.ship);
            if (m_lastApproachDoorId != doorInfo.doorFormId || m_lastApproachReason != res.reason) {
                m_lastApproachDoorId = doorInfo.doorFormId;
                m_lastApproachReason = res.reason;
                if (!res.eligible && res.reason != ShipApproachRejectReason::kOutOfTriggerRadius) {
                    REX::INFO("[Ship] Approach PREMOUNT_SKIP reason={} kind={} ship=0x{:08X} door=0x{:08X} dist={:.1f}m freeMB={} minFreeMB={}",
                        ToString(res.reason), ToString(kind), targetShip->GetFormID(), doorInfo.doorFormId,
                        distMeters, in.availPhysMB, cfg.ship.preMountMinFreeMB);
                }
            }
            if (!res.eligible) {
                return;
            }

            const double t0 = Engine::NowMs();
            if (!res.adopt && !Engine::AttachSpaceshipInteriorCell(targetShip)) {
                return;
            }
            const double attachMs = Engine::NowMs() - t0;

            {
                std::scoped_lock lock{ m_managedMutex };
                if (kind == ShipApproachPreMountKind::kLandedVerticalBay) {
                    m_managedMode = ManagedSubSceneMode::kApproachLandedVerticalBay;
                } else if (kind == ShipApproachPreMountKind::kLandedHorizontalBay) {
                    m_managedMode = ManagedSubSceneMode::kApproachLandedHorizontalBay;
                } else if (kind == ShipApproachPreMountKind::kDockedBoardPartner) {
                    m_managedMode = ManagedSubSceneMode::kApproachDockedBoardPartner;
                } else {
                    m_managedMode = ManagedSubSceneMode::kApproachDockedReturnHome;
                }
                m_managedApproachKind = kind;
                m_managedShipHandle = targetHandle;
                m_managedShipFormId = targetShip->GetFormID();
                m_managedShipCellFormId = doorInfo.destCellFormId;
                m_managedApproachDoorFormId = doorInfo.doorFormId;
                m_managedMountedMs = Engine::NowMs();
            }
            if (res.adopt) {
                REX::INFO("[Ship] Approach PREMOUNT_ADOPT kind={} ship=0x{:08X} cell=0x{:08X} door=0x{:08X} dist={:.1f}m",
                    ToString(kind), targetShip->GetFormID(), doorInfo.destCellFormId, doorInfo.doorFormId, distMeters);
                return;
            }

            REX::INFO("[Ship] Approach PREMOUNT_OK kind={} ship=0x{:08X} cell=0x{:08X} door=0x{:08X} dist={:.1f}m attachMs={:.2f} freeMB={}",
                ToString(kind), targetShip->GetFormID(), doorInfo.destCellFormId,
                doorInfo.doorFormId, distMeters, attachMs, in.availPhysMB);
        };

        // 3. Case A — Landed vertical-hatch (Nova/Deimos/Hope) or horizontal landing bay (Taiyo/Stroud)
        const bool wantVertApproach = cfg.ship.verticalBayApproachPreMount;
        const bool wantHorizApproach = cfg.ship.horizontalBayWalkThrough && cfg.ship.horizontalBayApproachPreMount;
        if (playerCellKind == InteriorCellKind::kNotInterior &&
            cfg.ship.landedEnabled && (wantVertApproach || wantHorizApproach)) {
            if (!Engine::IsSpaceshipRefLanded(hs) || Engine::IsSpaceshipRefDocked(hs) || Engine::IsRefInSpace(hs, true)) {
                return;
            }
            auto* const playerWs = player->parentCell->cellWorldspace;
            if (!playerWs || Engine::GetRefParentWorldSpaceSafe(hs) != playerWs) {
                return;
            }
            const float roughDist = Dist3DSafe(playerPos, hs->GetPosition());
            if (roughDist > cfg.ship.approachPreMountRadiusMeters + 60.0f) {
                return;
            }

            const std::uint32_t shipId = hs->GetFormID();
            const std::uint32_t shipCellId = hs->parentCell ? hs->parentCell->GetFormID() : 0u;

            auto validateLandedBayDoor = [&](RE::TESObjectREFR*        ref,
                                             Engine::DoorInfo&         outInfo,
                                             std::uint32_t&            outHandle,
                                             ShipApproachPreMountKind& outKind) -> bool {
                outKind = ShipApproachPreMountKind::kNone;
                if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
                    return false;
                }
                const auto base = ref->GetBaseObject();
                if (!base || !base->Is(RE::FormType::kDOOR)) {
                    return false;
                }
                const std::uint32_t baseId = base->GetFormID();
                if (wantVertApproach &&
                    ClassifyShipDoorGeometry(baseId) == ShipDoorGeometryClass::kVerticalLadderHatch) {
                    outKind = ShipApproachPreMountKind::kLandedVerticalBay;
                } else if (wantHorizApproach && IsOpenableHorizontalShipDoor(baseId)) {
                    outKind = ShipApproachPreMountKind::kLandedHorizontalBay;
                } else {
                    return false;
                }
                if (!Engine::InspectDoor(ref, outInfo) || outInfo.isExteriorDest ||
                    outInfo.destCellKind != InteriorCellKind::kSpaceshipInterior || !outInfo.destCell) {
                    return false;
                }
                const std::uint32_t h = Engine::LookupSpaceshipHandleByCellPtr(outInfo.destCell);
                if (h == 0u) {
                    return false;
                }
                auto ownerRef = Engine::ResolveLinkedDoor(h);
                if (!ownerRef || ownerRef.get() != hs) {
                    return false;
                }
                outHandle = h;
                return true;
            };

            Engine::DoorInfo         foundInfo{};
            std::uint32_t            foundHandle = 0u;
            ShipApproachPreMountKind foundKind = ShipApproachPreMountKind::kNone;
            bool                     found = false;

            if (m_cachedLandedDoorShipId == shipId && m_cachedLandedDoorCellId == shipCellId && m_cachedLandedDoorFormId != 0u) {
                if (auto* cachedRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_cachedLandedDoorFormId);
                    validateLandedBayDoor(cachedRef, foundInfo, foundHandle, foundKind)) {
                    found = true;
                } else {
                    m_cachedLandedDoorFormId = 0u;
                }
            }
            if (!found && player->crosshairRef) {
                found = validateLandedBayDoor(player->crosshairRef, foundInfo, foundHandle, foundKind);
            }
            if (!found && (m_cachedLandedDoorShipId != shipId || m_cachedLandedDoorCellId != shipCellId ||
                           (nowMs - m_cachedLandedDoorScanMs) >= 3000.0)) {
                m_cachedLandedDoorShipId = shipId;
                m_cachedLandedDoorCellId = shipCellId;
                m_cachedLandedDoorScanMs = nowMs;

                for (auto* const cell : Engine::CollectLandedShipCells(hs, playerWs, player->parentCell)) {
                    cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                        if (ref && validateLandedBayDoor(ref.get(), foundInfo, foundHandle, foundKind)) {
                            found = true;
                            return RE::BSContainer::ForEachResult::kStop;
                        }
                        return RE::BSContainer::ForEachResult::kContinue;
                    });
                    if (found) {
                        break;
                    }
                }
            }

            if (found && foundKind != ShipApproachPreMountKind::kNone) {
                m_cachedLandedDoorShipId = shipId;
                m_cachedLandedDoorCellId = shipCellId;
                m_cachedLandedDoorFormId = foundInfo.doorFormId;
                tryMountCandidate(
                    foundKind,
                    hs, foundHandle, foundInfo,
                    Dist3DSafe(playerPos, foundInfo.doorPos));
            }
            return;
        }

        // 4. Case B — Docked in-space home ship <-> partner vessel / starstation
        if ((playerCellKind == InteriorCellKind::kSpaceshipInterior ||
             playerCellKind == InteriorCellKind::kStandardInterior) &&
            cfg.ship.dockedEnabled && cfg.ship.dockedApproachPreMount) {
            if (Engine::IsSpaceshipRefLanded(hs) || !Engine::IsSpaceshipRefDocked(hs) || !Engine::IsRefInSpace(hs, true)) {
                return;
            }
            auto* const partner = Engine::GetDockedPartnerShipRef(hs);
            if (!partner || partner == hs || partner->IsDisabled() || partner->IsDeleted()) {
                return;
            }

            RE::NiPointer<RE::TESObjectREFR> srcShipStrong;
            RE::TESObjectREFR*               srcShip = nullptr;
            if (const std::uint32_t h = Engine::LookupSpaceshipHandleByCellPtr(player->parentCell); h != 0u) {
                srcShipStrong = Engine::ResolveLinkedDoor(h);
                srcShip = srcShipStrong.get();
            }
            if (!srcShip) {
                srcShip = Engine::GetActorSpaceshipRef(player, true);
            }

            ShipApproachPreMountKind kind = ShipApproachPreMountKind::kNone;
            RE::TESObjectREFR*       targetShip = nullptr;
            if (srcShip == hs) {
                kind = ShipApproachPreMountKind::kDockedBoardPartner;
                targetShip = partner;
            } else if (srcShip == partner) {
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
                    !outInfo.destCell || outInfo.destCell == player->parentCell ||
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
                    Dist3DSafe(playerPos, foundInfo.doorPos));
            }
        }
    }

    void ShipSubSceneManager::Hook_SwitchExtDetachShipInterior(std::uint32_t shipHandle)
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
                self.m_exitReturnRetainedShipFormId = self.m_managedShipFormId;
                self.m_exitReturnRetainedCellFormId = self.m_managedShipCellFormId;
                REX::INFO("[Ship] DEFER_EXIT_DETACH ship=0x{:08X} cell=0x{:08X} (return bay live behind Door B)",
                    self.m_managedShipFormId, self.m_managedShipCellFormId);
                return;
            }
        }
        s_origSwitchExtDetachShipInterior(shipHandle);
    }

    void ShipSubSceneManager::Hook_CockpitBoardSwapReq(
        void*                        playerSlot,
        Engine::TeleportRequestView* localReq)
    {
        auto&      self = GetSingleton();
        const auto cfg = ConfigManager::GetSingleton().Snapshot();

        if (cfg.enabled &&
            localReq != nullptr &&
            Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(localReq), sizeof(Engine::TeleportRequestView)) &&
            localReq->worldSpace == nullptr &&
            localReq->interiorCell != nullptr &&
            localReq->skipLoadingScreen == 0u) {
            auto* const player = RE::PlayerCharacter::GetSingleton();
            const auto  playerCellKind = Engine::ClassifyInteriorCell(player ? player->parentCell : nullptr);

            if (playerCellKind == InteriorCellKind::kNotInterior) {
                const auto ctx = self.EvaluateLiveLandedProbe(
                    ShipTransitionDirection::kBoardCockpit, player, nullptr, localReq);
                if (ctx.result.eligible) {
                    localReq->skipLoadingScreen = 1u;
                    if (cfg.preserveTravelAutosave && localReq->allowTravelAutosave == 0u) {
                        localReq->allowTravelAutosave = 1u;
                    }
                    self.ArmForDoorTransition(ArmedKind::kLandedCockpitBoard, Engine::NowMs());
                    if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() == 0u) {
                        Engine::WriteGlobalSkipLoadingScreen(1u);
                    }
                    REX::INFO("[Ship] BoardCockpit SEAMLESS ship=0x{:08X} cell=0x{:08X}",
                        ctx.shipFormId, ctx.shipCellFormId);
                } else {
                    REX::INFO("[Ship] BoardCockpit REJECT reason={}", ToString(ctx.result.reason));
                }
            } else {
                const auto ctx = self.EvaluateLiveDockedProbe(
                    ShipTransitionDirection::kDockedReturnCockpit, player, nullptr, localReq);
                if (ctx.result.eligible) {
                    localReq->skipLoadingScreen = 1u;
                    if (cfg.preserveTravelAutosave && localReq->allowTravelAutosave == 0u) {
                        localReq->allowTravelAutosave = 1u;
                    }
                    self.ArmForDoorTransition(ArmedKind::kDockedCockpitReturn, Engine::NowMs());
                    if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() == 0u) {
                        Engine::WriteGlobalSkipLoadingScreen(1u);
                    }
                    REX::INFO("[Ship] DockedReturnCockpit SEAMLESS homeShip=0x{:08X} cell=0x{:08X}",
                        ctx.homeShipFormId, ctx.destCellFormId);
                } else {
                    REX::INFO("[Ship] DockedReturnCockpit REJECT reason={}", ToString(ctx.result.reason));
                }
            }
        }

        s_origCockpitBoardSwapReq(playerSlot, localReq);
    }

    void ShipSubSceneManager::Hook_TakeoffExitSwapReq(
        void*                        playerSlot,
        Engine::TeleportRequestView* localReq)
    {
        auto&      self = GetSingleton();
        const auto cfg = ConfigManager::GetSingleton().Snapshot();

        if (cfg.enabled &&
            localReq != nullptr &&
            Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(localReq), sizeof(Engine::TeleportRequestView)) &&
            localReq->worldSpace != nullptr &&
            localReq->interiorCell == nullptr &&
            localReq->skipLoadingScreen == 0u) {
            auto* const player = RE::PlayerCharacter::GetSingleton();
            const auto  ctx = self.EvaluateLiveLandedProbe(
                ShipTransitionDirection::kExitCockpit, player, nullptr, localReq);
            if (ctx.result.eligible) {
                localReq->skipLoadingScreen = 1u;
                if (cfg.preserveTravelAutosave && localReq->allowTravelAutosave == 0u) {
                    localReq->allowTravelAutosave = 1u;
                }
                self.ArmForDoorTransition(ArmedKind::kLandedCockpitExit, Engine::NowMs());
                if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() == 0u) {
                    Engine::WriteGlobalSkipLoadingScreen(1u);
                }
                REX::INFO("[Ship] ExitCockpit SEAMLESS ship=0x{:08X} ws=0x{:08X}",
                    ctx.shipFormId, localReq->worldSpace->GetFormID());
            } else {
                REX::INFO("[Ship] ExitCockpit REJECT reason={}", ToString(ctx.result.reason));
            }
        }

        s_origTakeoffExitSwapReq(playerSlot, localReq);
    }

    void ShipSubSceneManager::Hook_DockedCockpitBoardDoorTeleport(
        void*         baseDoor,
        std::uint32_t doorRefHandle)
    {
        auto&      self = GetSingleton();
        const auto cfg = ConfigManager::GetSingleton().Snapshot();

        struct ScopedFlagGuard
        {
            ShipSubSceneManager& mgr;
            std::uint8_t*        flagsPtr{ nullptr };
            std::uint8_t         origFlags{ 0 };
            bool                 injected{ false };
            bool                 prevActive{ false };
            std::uint32_t        prevDoorId{ 0 };
            bool                 prevAutosave{ true };

            ScopedFlagGuard(
                ShipSubSceneManager& mgrRef,
                std::uint8_t*        fPtr,
                bool                 inject,
                std::uint32_t        doorId,
                bool                 preserveAutosave) noexcept
                : mgr(mgrRef)
                , flagsPtr(fPtr)
                , injected(inject && fPtr != nullptr)
                , prevActive(mgrRef.m_scopedDockedCockpitActive)
                , prevDoorId(mgrRef.m_scopedDockedCockpitDoorId)
                , prevAutosave(mgrRef.m_scopedDockedCockpitPreserveAutosave)
            {
                if (injected) {
                    origFlags = *flagsPtr;
                    *flagsPtr = static_cast<std::uint8_t>(origFlags | Engine::kTeleportFlagNoFade);
                    mgr.m_scopedDockedCockpitActive = true;
                    mgr.m_scopedDockedCockpitDoorId = doorId;
                    mgr.m_scopedDockedCockpitPreserveAutosave = preserveAutosave;
                }
            }

            ~ScopedFlagGuard() noexcept
            {
                if (injected) {
                    *flagsPtr = origFlags;
                    mgr.m_scopedDockedCockpitActive = prevActive;
                    mgr.m_scopedDockedCockpitDoorId = prevDoorId;
                    mgr.m_scopedDockedCockpitPreserveAutosave = prevAutosave;
                }
            }
        };

        std::uint8_t* flagsPtr = nullptr;
        std::uint32_t doorId = 0u;
        bool          inject = false;

        if (cfg.enabled && doorRefHandle != 0u) {
            if (auto doorRef = Engine::ResolveLinkedDoor(doorRefHandle); doorRef) {
                Engine::DoorInfo info{};
                if (Engine::InspectDoor(doorRef.get(), info) && info.teleportData != nullptr) {
                    auto* const player = RE::PlayerCharacter::GetSingleton();
                    const auto  ctx = self.EvaluateLiveDockedProbe(
                        ShipTransitionDirection::kDockedBoardCockpit, player, &info, nullptr);
                    if (ctx.result.eligible) {
                        flagsPtr = &info.teleportData->flags;
                        doorId = info.doorFormId;
                        inject = true;
                        self.ArmForDoorTransition(ArmedKind::kDockedCockpitBoard, Engine::NowMs());
                        if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() == 0u) {
                            Engine::WriteGlobalSkipLoadingScreen(1u);
                        }
                        REX::INFO("[Ship] DockedBoardCockpit SEAMLESS door=0x{:08X} partner=0x{:08X} dest=0x{:08X}",
                            doorId, ctx.partnerShipFormId, ctx.destCellFormId);
                    } else {
                        REX::INFO("[Ship] DockedBoardCockpit REJECT reason={}", ToString(ctx.result.reason));
                    }
                }
            }
        }

        ScopedFlagGuard guard{ self, flagsPtr, inject, doorId, cfg.preserveTravelAutosave };
        s_origDockedCockpitBoardDoorTeleport(baseDoor, doorRefHandle);
    }
}
