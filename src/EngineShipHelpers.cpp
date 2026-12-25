#include "EngineBindings.h"

#include <cstring>

namespace OSF::Seamless::Engine
{
    namespace
    {
        std::atomic<bool> g_shipBoardingHelpersVerified{ false };
        std::atomic<bool> g_shipSubSceneHelpersVerified{ false };

        [[nodiscard]] bool CheckCall(const char* label, std::uint64_t callerId, std::ptrdiff_t offset, std::uint64_t targetId) noexcept
        {
            const auto     callsite = REL::ID(callerId).address() + static_cast<std::uintptr_t>(offset);
            const auto     expectedTarget = REL::ID(targetId).address();
            std::uintptr_t actualTarget = 0u;
            if (!VerifyCallRel32(callsite, expectedTarget, actualTarget)) {
                REX::ERROR("[Ship] Verification FAILED for {} at RVA 0x{:X}: expected RVA 0x{:X}, got RVA 0x{:X}",
                    label, ToRva(callsite), ToRva(expectedTarget), ToRva(actualTarget));
                return false;
            }
            return true;
        }

        [[nodiscard]] bool CheckJmpRel32(const char* label, std::uint64_t callerId, std::ptrdiff_t offset, std::uint64_t targetId) noexcept
        {
            const auto site = REL::ID(callerId).address() + static_cast<std::uintptr_t>(offset);
            const auto expectedTarget = REL::ID(targetId).address();
            if (!IsReadableRange(site, 5u)) {
                REX::ERROR("[Ship] Verification FAILED for {} at RVA 0x{:X}: unreadable", label, ToRva(site));
                return false;
            }
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(site);
            if (bytes[0] != 0xE9u) {
                REX::ERROR("[Ship] Verification FAILED for {} at RVA 0x{:X}: expected E9 jmp, got 0x{:02X}",
                    label, ToRva(site), bytes[0]);
                return false;
            }
            std::int32_t disp = 0;
            std::memcpy(&disp, bytes + 1, sizeof(disp));
            const auto actualTarget = static_cast<std::uintptr_t>(
                static_cast<std::intptr_t>(site + 5u) + static_cast<std::intptr_t>(disp));
            if (actualTarget != expectedTarget) {
                REX::ERROR("[Ship] Verification FAILED for {} at RVA 0x{:X}: expected RVA 0x{:X}, got RVA 0x{:X}",
                    label, ToRva(site), ToRva(expectedTarget), ToRva(actualTarget));
                return false;
            }
            return true;
        }
    }

    bool VerifyShipBoardingHelpers() noexcept
    {
        g_shipBoardingHelpersVerified.store(false, std::memory_order_release);

        static constexpr std::uint8_t kMovRcxRip[3] = { 0x48, 0x8B, 0x0D };
        const bool                    ok =
            CheckCall("DoorTeleport->DecRef", IDs::DoorTeleport, Offsets::kDoorTeleportShipExtDecRefCall, IDs::TESObjectREFR_DecRef) &&
            CheckCall("DoorTeleport->IsSpaceshipExterior", IDs::DoorTeleport, Offsets::kDoorTeleportIsShipExtCall, IDs::IsSpaceshipExterior) &&
            CheckCall("DoorTeleport->SpaceshipLookupByCellPtr", IDs::DoorTeleport, Offsets::kDoorTeleportShipLookupPtrCall, IDs::SpaceshipLookupByCellPtr) &&
            CheckCall("DoorTeleport->IsInSpace", IDs::DoorTeleport, Offsets::kDoorTeleportIsInSpaceCall, IDs::IsInSpace) &&
            CheckCall("DoorTeleport->RefrGetParentWorldSpace", IDs::DoorTeleport, Offsets::kDoorTeleportGetParentWsCall, IDs::Refr_GetParentWorldSpace) &&
            CheckCall("SpaceshipIsShipInExterior->LookupByCellPtr", IDs::SpaceshipIsShipInExterior, Offsets::kShipIsInExtLookupPtrCall, IDs::SpaceshipLookupByCellPtr) &&
            CheckCall("SpaceshipIsShipInExterior->HandleLookup", IDs::SpaceshipIsShipInExterior, Offsets::kShipIsInExtHandleLookupCall, IDs::HandleManagerLookup) &&
            CheckCall("SpaceshipIsShipInExterior->DecRef", IDs::SpaceshipIsShipInExterior, Offsets::kShipIsInExtDecRefCall, IDs::TESObjectREFR_DecRef) &&
            CheckCall("SpaceshipReference_IsLanded->GetParentWS1", IDs::SpaceshipReference_IsLanded, Offsets::kShipIsLandedGetParentWs1Call, IDs::Refr_GetParentWorldSpace) &&
            CheckCall("SpaceshipReference_IsLanded->GetParentWS2", IDs::SpaceshipReference_IsLanded, Offsets::kShipIsLandedGetParentWs2Call, IDs::Refr_GetParentWorldSpace) &&
            CheckCall("IsInSpace->LookupByCellFormID", IDs::IsInSpace, Offsets::kIsInSpaceLookupFormIdCall, IDs::SpaceshipLookupByCellFormID) &&
            CheckCall("Actor_GetSpaceship->LookupByCellFormID", IDs::Actor_GetSpaceship, Offsets::kActorGetShipLookupFormIdCall, IDs::SpaceshipLookupByCellFormID) &&
            CheckCall("Game_GetPlayerHomeSpaceShip->Player_GetHomeShip", IDs::Game_GetPlayerHomeSpaceShip, Offsets::kGameHomeShipGetHomeCall, IDs::Player_GetHomeShip) &&
            CheckCall("Game_GetPlayerHomeSpaceShip->DecRef", IDs::Game_GetPlayerHomeSpaceShip, Offsets::kGameHomeShipDecRefCall, IDs::TESObjectREFR_DecRef) &&
            VerifyRipTarget("CondSpaceCombat->SpaceCombatMgrPtr", IDs::Cond_IsPlayerInSpaceCombat, Offsets::kCondSpaceCombatMgrLoad, kMovRcxRip, sizeof(kMovRcxRip), IDs::SpaceCombatMgrPtr) &&
            CheckCall("CondSpaceCombat->IsPlayerInSpaceCombat", IDs::Cond_IsPlayerInSpaceCombat, Offsets::kCondSpaceCombatCall, IDs::IsPlayerInSpaceCombat) &&
            CheckCall("IsPlayerInSpaceCombat->LockRead", IDs::IsPlayerInSpaceCombat, Offsets::kIsSpaceCombatLockReadCall, IDs::BSReadWriteLock_LockRead) &&
            CheckCall("UIMenuShipLoadToCockpit->Actor_GetSpaceship", IDs::UIMenuShipLoadToCockpit, Offsets::kCockpitBoardGetShipCall, IDs::Actor_GetSpaceship) &&
            CheckCall("TakeoffExit->Actor_GetSpaceship", IDs::TakeoffMenu_ExitShip_Travel, Offsets::kTakeoffExitGetShipCall, IDs::Actor_GetSpaceship) &&
            CheckCall("TakeoffExit->IsLanded", IDs::TakeoffMenu_ExitShip_Travel, Offsets::kTakeoffExitIsLandedCall, IDs::SpaceshipReference_IsLanded) &&
            CheckCall("TakeoffExit->IsDocked", IDs::TakeoffMenu_ExitShip_Travel, Offsets::kTakeoffExitIsDockedCall, IDs::Spaceship_IsDocked) &&
            CheckCall("TakeoffExit->GetParentWS", IDs::TakeoffMenu_ExitShip_Travel, Offsets::kTakeoffExitGetParentWsCall, IDs::Refr_GetParentWorldSpace) &&
            CheckCall("TakeoffExit->BoardDocked", IDs::TakeoffMenu_ExitShip_Travel, Offsets::kTakeoffExitBoardDockedCall, IDs::TakeoffMenu_BoardDocked) &&
            CheckCall("BoardDocked->GetPlayerShip", IDs::TakeoffMenu_BoardDocked, Offsets::kDockedBoardGetPlayerShipCall, IDs::Actor_GetSpaceship) &&
            CheckCall("BoardDocked->GetDestShip", IDs::TakeoffMenu_BoardDocked, Offsets::kDockedBoardGetDestShipCall, IDs::Actor_GetSpaceship) &&
            CheckCall("BoardDocked->DoorTeleport", IDs::TakeoffMenu_BoardDocked, Offsets::kDockedBoardDoorTeleportCall, IDs::DoorTeleport) &&
            CheckCall("ShipIsDocked->GetLinkedRef", IDs::Spaceship_IsDocked, Offsets::kShipIsDockedGetLinkedRefCall, IDs::ExtraDataList_GetLinkedRefByKw) &&
            CheckCall("ShipGetDockedPartner->GetLinkedRef", IDs::Spaceship_GetDockedPartner, Offsets::kShipGetDockedPartnerLinkedRefCall, IDs::ExtraDataList_GetLinkedRefByKw) &&
            CheckCall("ShipGetDockedPartner->HasDockedKw", IDs::Spaceship_GetDockedPartner, Offsets::kShipGetDockedPartnerHasKwCall, IDs::Spaceship_HasDockedKeyword) &&
            CheckJmpRel32("ShipGetDockedPartner->Actor_GetSpaceship", IDs::Spaceship_GetDockedPartner, Offsets::kShipGetDockedPartnerGetShipJmp, IDs::Actor_GetSpaceship);

        g_shipBoardingHelpersVerified.store(ok, std::memory_order_release);
        if (ok) {
            REX::INFO("[Ship] Verified landed & docked spaceship bindings on Starfield 1.16.244.0");
        }
        return ok;
    }

    bool IsShipBoardingHelpersVerified() noexcept
    {
        return g_shipBoardingHelpersVerified.load(std::memory_order_acquire);
    }

    bool VerifyShipSubSceneHelpers() noexcept
    {
        g_shipSubSceneHelpersVerified.store(false, std::memory_order_release);

        const bool ok =
            CheckCall("SwitchInteriorCell->AttachShipCell", IDs::SwitchInteriorCell, Offsets::kSwitchIntAttachShipCellCall, IDs::Spaceship_AttachInteriorCell) &&
            CheckCall("SwitchExteriorGrid->DetachShipCellByHandle", IDs::SwitchExteriorGrid, Offsets::kSwitchExtDetachShipCellCall, IDs::Spaceship_DetachInteriorCellByHandle) &&
            CheckCall("Spaceship_AttachInteriorCell->AttachNewCellDB", IDs::Spaceship_AttachInteriorCell, Offsets::kShipAttachInteriorAttachNewDbCall, IDs::AttachNewCellDB) &&
            CheckCall("Spaceship_DetachByHandle->DetachInteriorCell", IDs::Spaceship_DetachInteriorCellByHandle, Offsets::kShipDetachByHandleDetachCall, IDs::Spaceship_DetachInteriorCell) &&
            CheckJmpRel32("Spaceship_DetachByHandle->DecRef", IDs::Spaceship_DetachInteriorCellByHandle, Offsets::kShipDetachByHandleDecRefJmp, IDs::TESObjectREFR_DecRef);

        g_shipSubSceneHelpersVerified.store(ok, std::memory_order_release);
        if (ok) {
            REX::INFO("[Ship] Verified Spaceship::AttachInteriorCell (57041) & DetachInteriorCellByHandle (57118)");
        }
        return ok;
    }

    void DecRefObjectRefr(RE::TESObjectREFR* ref) noexcept
    {
        if (!ref || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return;
        }
        using decRef_t = void (*)(RE::TESObjectREFR*);
        static REL::Relocation<decRef_t> fn{ REL::ID(IDs::TESObjectREFR_DecRef) };
        fn(ref);
    }

    bool IsCellSpaceshipExterior(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return false;
        }
        using fn_t = bool (*)(const RE::TESObjectCELL*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::IsSpaceshipExterior) };
        return fn(cell);
    }

    bool IsShipInExteriorByCell(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return false;
        }
        using fn_t = bool (*)(const RE::TESObjectCELL*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::SpaceshipIsShipInExterior) };
        return fn(cell);
    }

    bool IsSpaceshipRefLanded(const RE::TESObjectREFR* shipRef) noexcept
    {
        if (!shipRef || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return false;
        }
        using fn_t = bool (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::SpaceshipReference_IsLanded) };
        return fn(shipRef);
    }

    bool IsSpaceshipRefDocked(const RE::TESObjectREFR* shipRef) noexcept
    {
        if (!shipRef || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return true;  // fail closed
        }
        using fn_t = bool (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Spaceship_IsDocked) };
        return fn(shipRef);
    }

    RE::TESObjectREFR* GetDockedPartnerShipRef(const RE::TESObjectREFR* shipRef) noexcept
    {
        if (!shipRef || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return nullptr;
        }
        if (!ProbeReadable(reinterpret_cast<std::uintptr_t>(shipRef), sizeof(RE::TESObjectREFR)) ||
            !shipRef->extraDataList) {
            return nullptr;
        }
        using fn_t = RE::TESObjectREFR* (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Spaceship_GetDockedPartner) };
        return fn(shipRef);
    }

    bool IsRefInSpace(const RE::TESObjectREFR* ref, bool includeRuntimeShipInt) noexcept
    {
        if (!ref || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return true;  // fail closed
        }
        using fn_t = bool (*)(const RE::TESObjectREFR*, bool);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::IsInSpace) };
        return fn(ref, includeRuntimeShipInt);
    }

    RE::TESObjectREFR* GetActorSpaceshipRef(const RE::TESObjectREFR* ref, bool includeRuntimeShipInt) noexcept
    {
        if (!ref || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return nullptr;
        }
        using fn_t = RE::TESObjectREFR* (*)(const RE::TESObjectREFR*, bool);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Actor_GetSpaceship) };
        return fn(ref, includeRuntimeShipInt);
    }

    std::uint32_t LookupSpaceshipHandleByCellPtr(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return 0u;
        }
        using fn_t = std::uint32_t* (*)(std::uint32_t*, void*, const RE::TESObjectCELL*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::SpaceshipLookupByCellPtr) };
        std::uint32_t                outHandle = 0u;
        (void)fn(&outHandle, nullptr, cell);
        return outHandle;
    }

    ScopedRefrPtr GetPlayerHomeShipSafe(RE::PlayerCharacter* player) noexcept
    {
        if (!player || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return ScopedRefrPtr{};
        }
        using fn_t = RE::TESObjectREFR** (*)(RE::PlayerCharacter*, RE::TESObjectREFR**);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Player_GetHomeShip) };
        RE::TESObjectREFR*           outRef = nullptr;
        (void)fn(player, &outRef);
        return ScopedRefrPtr{ outRef };
    }

    RE::TESWorldSpace* GetRefParentWorldSpaceSafe(const RE::TESObjectREFR* ref) noexcept
    {
        if (!ref || !g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return nullptr;
        }
        using fn_t = RE::TESWorldSpace* (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Refr_GetParentWorldSpace) };
        return fn(ref);
    }

    bool IsPlayerInSpaceCombatSafe() noexcept
    {
        if (!g_shipBoardingHelpersVerified.load(std::memory_order_acquire)) {
            return true;  // fail closed
        }
        static REL::Relocation<void**> mgrPtr{ REL::ID(IDs::SpaceCombatMgrPtr) };
        if (!mgrPtr || !ProbeReadable(mgrPtr.address(), sizeof(void*))) {
            return true;
        }
        void* const mgr = *mgrPtr;
        if (!mgr || !ProbeReadable(reinterpret_cast<std::uintptr_t>(mgr), 0x60u)) {
            return false;
        }
        using fn_t = bool (*)(void*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::IsPlayerInSpaceCombat) };
        return fn(mgr);
    }

    bool CellHasMountedSubScene(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell) {
            return false;
        }
        const auto cellAddr = reinterpret_cast<std::uintptr_t>(cell);
        if (!ProbeReadable(cellAddr + 0x120u, sizeof(std::uintptr_t))) {
            return false;
        }
        std::uintptr_t loadedData = 0u;
        std::memcpy(&loadedData, reinterpret_cast<const void*>(cellAddr + 0x120u), sizeof(loadedData));
        if (loadedData == 0u || !ProbeReadable(loadedData + 0x128u, sizeof(void*))) {
            return false;
        }
        void* subScene = nullptr;
        std::memcpy(&subScene, reinterpret_cast<const void*>(loadedData + 0x128u), sizeof(subScene));
        return subScene != nullptr;
    }

    bool AttachSpaceshipInteriorCell(RE::TESObjectREFR* shipRef) noexcept
    {
        if (!shipRef || !g_shipSubSceneHelpersVerified.load(std::memory_order_acquire) ||
            !ProbeReadable(reinterpret_cast<std::uintptr_t>(shipRef), sizeof(RE::TESObjectREFR)) ||
            shipRef->IsDisabled() || shipRef->IsDeleted()) {
            return false;
        }
        using fn_t = void (*)(RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Spaceship_AttachInteriorCell) };
        fn(shipRef);
        return true;
    }

    bool DetachSpaceshipInteriorCellByHandle(std::uint32_t shipHandle) noexcept
    {
        if (shipHandle == 0u || !g_shipSubSceneHelpersVerified.load(std::memory_order_acquire)) {
            return false;
        }
        using fn_t = void (*)(std::uint32_t);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Spaceship_DetachInteriorCellByHandle) };
        fn(shipHandle);
        return true;
    }
}
