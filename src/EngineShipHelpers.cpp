#include "EngineBindings.h"

#include <cstring>

namespace OSF::Seamless::Engine
{
    void DecRefObjectRefr(RE::TESObjectREFR* ref) noexcept
    {
        if (!ref) {
            return;
        }
        using decRef_t = void (*)(RE::TESObjectREFR*);
        static REL::Relocation<decRef_t> fn{ REL::ID(IDs::TESObjectREFR_DecRef) };
        fn(ref);
    }

    bool IsCellSpaceshipExterior(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell) {
            return false;
        }
        using fn_t = bool (*)(const RE::TESObjectCELL*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::IsSpaceshipExterior) };
        return fn(cell);
    }

    bool IsShipInExteriorByCell(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell) {
            return false;
        }
        using fn_t = bool (*)(const RE::TESObjectCELL*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::SpaceshipIsShipInExterior) };
        return fn(cell);
    }

    bool IsSpaceshipRefLanded(const RE::TESObjectREFR* shipRef) noexcept
    {
        if (!shipRef) {
            return false;
        }
        using fn_t = bool (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::SpaceshipReference_IsLanded) };
        return fn(shipRef);
    }

    bool IsSpaceshipRefDocked(const RE::TESObjectREFR* shipRef) noexcept
    {
        if (!shipRef) {
            return true;  // fail closed
        }
        using fn_t = bool (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Spaceship_IsDocked) };
        return fn(shipRef);
    }

    RE::TESObjectREFR* GetDockedPartnerShipRef(const RE::TESObjectREFR* shipRef) noexcept
    {
        if (!shipRef) {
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

    bool IsStarstation(RE::TESObjectREFR& ship)
    {
        constexpr RE::TESFormID kIsStarstation = 0x003402A3;  // what the game's own docking script goes by

        auto* const keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(kIsStarstation);
        return keyword && ship.HasKeyword(keyword);
    }

    bool IsRefInSpace(const RE::TESObjectREFR* ref, bool includeRuntimeShipInt) noexcept
    {
        if (!ref) {
            return true;  // fail closed
        }
        using fn_t = bool (*)(const RE::TESObjectREFR*, bool);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::IsInSpace) };
        return fn(ref, includeRuntimeShipInt);
    }

    RE::TESObjectREFR* GetActorSpaceshipRef(const RE::TESObjectREFR* ref, bool includeRuntimeShipInt) noexcept
    {
        if (!ref) {
            return nullptr;
        }
        using fn_t = RE::TESObjectREFR* (*)(const RE::TESObjectREFR*, bool);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Actor_GetSpaceship) };
        return fn(ref, includeRuntimeShipInt);
    }

    std::uint32_t LookupSpaceshipHandleByCellPtr(const RE::TESObjectCELL* cell) noexcept
    {
        if (!cell) {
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
        if (!player) {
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
        if (!ref) {
            return nullptr;
        }
        using fn_t = RE::TESWorldSpace* (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Refr_GetParentWorldSpace) };
        return fn(ref);
    }

    bool IsPlayerInSpaceCombatSafe() noexcept
    {
        static REL::Relocation<void**> mgrPtr{ REL::ID(IDs::SpaceCombatMgrPtr) };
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
        if (!shipRef ||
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
        if (shipHandle == 0u) {
            return false;
        }
        using fn_t = void (*)(std::uint32_t);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Spaceship_DetachInteriorCellByHandle) };
        fn(shipHandle);
        return true;
    }
}
