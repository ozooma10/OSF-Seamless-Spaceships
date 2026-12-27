#include "EngineBindings.h"

#include <cmath>
#include <cstring>

namespace OSF::Seamless::Engine
{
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
        constexpr RE::TESFormID kIsStarstation = 0x003402A3;  // IsStarstation, what the game's own docking script goes by

        auto* const keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(kIsStarstation);
        return keyword && ship.HasKeyword(keyword);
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

    RE::NiPointer<RE::TESObjectREFR> GetShipOfCell(const RE::TESObjectCELL* cell) noexcept
    {
        return ResolveLinkedDoor(LookupSpaceshipHandleByCellPtr(cell));
    }

    RE::TESObjectREFR* GetShipOfOutsidePart(const RE::TESObjectREFR& part) noexcept
    {
        if (!part.extraDataList) {
            return nullptr;
        }
        using fn_t = RE::TESObjectREFR* (*)(const RE::TESObjectREFR*);
        static REL::Relocation<fn_t> fn{ REL::ID(IDs::Spaceship_GetExteriorRefOwner) };
        return fn(&part);
    }

    RE::NiPointer<RE::TESObjectREFR> GetPlayerHomeShipSafe(RE::PlayerCharacter* player) noexcept
    {
        RE::NiPointer<RE::TESObjectREFR> homeShip;
        if (player) {
            using fn_t = void (*)(RE::PlayerCharacter*, RE::NiPointer<RE::TESObjectREFR>*);
            static REL::Relocation<fn_t> fn{ REL::ID(IDs::Player_GetHomeShip) };
            fn(player, &homeShip);
        }
        return homeShip;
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

    bool IsShipStillLanded(std::uint32_t shipFormId)
    {
        if (shipFormId == 0u) {
            return true;
        }
        auto* const ship = RE::TESForm::LookupByID<RE::TESObjectREFR>(shipFormId);
        return ship && !ship->IsDisabled() && !ship->IsDeleted() && ship->IsSpaceshipLanded() && !ship->IsInSpace(true);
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

    RE::NiPoint3 ShipPointToWorld(const RE::TESObjectREFR& ship, const RE::NiPoint3& point) noexcept
    {
        constexpr float kFarthestMeters = 200.0f;
        const auto      shipPos = ship.GetPosition();
        if (!(std::fabs(point.x) <= kFarthestMeters && std::fabs(point.y) <= kFarthestMeters && std::fabs(point.z) <= kFarthestMeters)) {
            return shipPos;
        }
        const Vec3 pos = PlaceFrom({ shipPos.x, shipPos.y, shipPos.z }, ship.GetAngleZ(), { point.x, point.y, point.z });
        return { pos.x, pos.y, pos.z };
    }
}
