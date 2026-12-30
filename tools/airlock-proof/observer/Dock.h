#pragma once
#include "Orbit.h"

#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <string>

// Only used by the disposable docked fixture. Resolve both ends through the
// current home ship, never through a recorded FF reference or a fixed port.
namespace Dock
{
    namespace Engine = OSF::Seamless::Engine;
    constexpr RE::TESFormID kEye = 0x12894;
    constexpr RE::TESFormID kHall = 0x1285B;
    constexpr RE::TESFormID kOrbit = 0x1285A;

    inline bool g_enabled{};
    inline std::atomic<RE::TESFormID> g_shipCell{};

    struct End
    {
        RE::TESFormID port{};
        RE::TESFormID cell{};
        RE::NiPoint3 origin{};
        float yaw{};

        RE::NiPoint3 ToWorld(const RE::NiPoint3& local) const
        {
            return { origin.x + local.x * std::cos(yaw) + local.y * std::sin(yaw),
                     origin.y - local.x * std::sin(yaw) + local.y * std::cos(yaw), origin.z + local.z };
        }

        RE::NiPoint3 ToLocal(const RE::NiPoint3& at) const
        {
            const auto delta = at - origin;
            return { delta.x * std::cos(yaw) - delta.y * std::sin(yaw),
                     delta.x * std::sin(yaw) + delta.y * std::cos(yaw), delta.z };
        }
    };

    inline std::array<End, 2> g_ends{};

    inline bool IsEndpoint(RE::TESFormID cell, RE::TESFormID room)
    {
        if (const auto ship = g_shipCell.load()) {
            return cell == ship || cell == kHall;
        }
        return room && (cell == room - 2 || cell == room - 1);
    }

    inline RE::NiPoint3 Local(RE::TESFormID cell, const RE::NiPoint3& pos)
    {
        if (!g_shipCell.load()) {
            return pos;
        }
        for (const auto& end : g_ends) {
            if (cell == end.cell) {
                return end.ToLocal(pos);
            }
        }
        return pos;
    }

    // 1.16.244 v21. RefMoveTo (66148+4FF) delegates to 66149 for references
    // other than the player and home ship. CommonLibSF has no equivalent
    // cross-cell placement API. Both destinations here are interiors.
    inline bool Place(const End& end, RE::TESFormID index, unsigned int side)
    {
        auto* target = RE::TESForm::LookupByID<RE::TESObjectCELL>(end.cell);
        if (!target || !target->IsInterior()) {
            return false;
        }
        using Move = void (*)(RE::TESObjectREFR*, const RE::NiPoint3*, const RE::NiPoint3*, RE::TESObjectCELL*, RE::TESWorldSpace*);
        static REL::Relocation<Move> move{ REL::ID(66149) };
        const auto pieces = 11 + side;
        for (unsigned int n = 0; n <= pieces; ++n) {
            const auto id = index + (n == pieces ? 0x810 + side : 0x830 + 0x40 * side + n);
            auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(id);
            if (!ref || ref->IsDeleted() || !ref->GetBaseObject() ||
                (ref->parentCell && ref->parentCell->GetFormID() != index + 0x800 + side)) {
                REX::ERROR("[Dock] No movable fixture ref={:08X}", id);
                return false;
            }
            const auto pos = end.ToWorld(ref->GetPosition());
            auto angle = ref->GetAngle();
            angle.z += end.yaw;
            move(ref, &pos, &angle, target, nullptr);
            if (ref->parentCell != target || ref->GetPosition().GetDistance(pos) > .005f) {
                REX::ERROR("[Dock] Failed placing ref={:08X} target={:08X} actual={:08X}", id, end.cell,
                    ref->parentCell ? ref->parentCell->GetFormID() : 0);
                return false;
            }
        }
        REX::INFO("[Dock] mounted={:08X} x={:.4f} y={:.4f} z={:.4f} yaw={:.6f}", end.cell,
            end.origin.x, end.origin.y, end.origin.z, end.yaw);
        return true;
    }

    inline void Mount(RE::PlayerCharacter& player, RE::TESFormID index)
    {
        const auto home = Engine::GetPlayerHomeShipSafe(&player);
        const auto* partner = home && home->IsSpaceshipDocked() ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
        const auto orbit = Orbit::Observe();
        if (!partner || partner->GetFormID() != kEye || !home->IsInSpace(true) || home->IsSpaceshipLanded() ||
            !orbit.attached || !orbit.space || !g_ends[0].cell || g_ends[0].cell != player.parentCell->GetFormID() ||
            Engine::GetShipOfCell(player.parentCell) != home) {
            REX::ERROR("[Dock] Cannot verify dock");
            return;
        }
        // The Silent Runner's walking surface is above its docking door pivot.
        // Measure it standing in the passage before installing the matching deck.
        if (std::abs(player.GetPositionZ() - g_ends[0].origin.z) > .2f) {
            REX::ERROR("[Dock] Player is away from the deck");
            return;
        }
        g_ends[0].origin.z = player.GetPositionZ();
        if (Place(g_ends[1], index, 1) && Place(g_ends[0], index, 0)) {
            g_shipCell = g_ends[0].cell;
        }
    }

    // Preload via the ship's own loader while the player is still approaching.
    // A generic preload can produce a loaded cell with no ship modules.
    inline void PrepareDestination(bool fromShip)
    {
        const auto ship = g_shipCell.load();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->parentCell || player->parentCell->GetFormID() != (fromShip ? ship : kHall)) {
            return;
        }
        const auto home = Engine::GetPlayerHomeShipSafe(player);
        auto* partner = home && home->IsSpaceshipDocked() ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
        auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(fromShip ? kHall : ship);
        auto* target = fromShip ? partner : home.get();
        if (!cell || !partner || partner->GetFormID() != kEye || Engine::GetShipOfCell(cell).get() != target ||
            !home->IsInSpace(true) || partner->IsDisabled() || partner->IsDeleted()) {
            REX::ERROR("[Dock] Destination is no longer docked");
            return;
        }
        if (!Engine::CellHasMountedSubScene(cell) && !Engine::AttachSpaceshipInteriorCell(target)) {
            REX::ERROR("[Dock] Cannot prepare {:08X}", cell->GetFormID());
            return;
        }
        REX::INFO("[Dock] Prepared {:08X}", cell->GetFormID());
    }

    inline void Survey(RE::PlayerCharacter& player)
    {
        static ULONGLONG last{};
        const auto now = ::GetTickCount64();
        if (now - last < 1000) {
            return;
        }
        last = now;
        const auto home = Engine::GetPlayerHomeShipSafe(&player);
        if (!home || home->IsDisabled() || home->IsDeleted()) {
            return;
        }
        const bool docked = home->IsSpaceshipDocked();
        const auto* partner = Engine::GetDockedPartnerShipRef(home.get());
        auto* cell = player.parentCell;
        const auto owner = cell->IsInterior() ? Engine::GetShipOfCell(cell) : nullptr;
        const auto orbit = Orbit::Observe();
        auto* station = RE::TESForm::LookupByID<RE::TESObjectREFR>(kEye);
        const auto placement = [](const RE::TESObjectREFR* ref) {
            if (!ref) {
                return std::string("missing");
            }
            const auto pos = ref->GetPosition();
            const auto rot = ref->GetAngle();
            return std::format("{:.4f},{:.4f},{:.4f},{:.6f},{:.6f},{:.6f}", pos.x, pos.y, pos.z, rot.x, rot.y, rot.z);
        };
        const auto port = [](const End& end) -> RE::TESFormID {
            auto* door = end.port ? RE::TESForm::LookupByID<RE::TESObjectREFR>(end.port) : nullptr;
            const auto* extra = door && door->extraDataList ? door->extraDataList->GetByType<RE::ExtraTeleport>() : nullptr;
            if (extra && extra->teleportData) {
                const auto linked = extra->teleportData->linkedDoor.get();
                return linked ? linked->GetFormID() : 0;
            }
            return 0;
        };
        REX::INFO("[Dock] home={:08X} cell={:08X} owner={:08X} partner={:08X} inSpace={} docked={} landed={} home3D={} "
                  "galaxy={:08X} space={} attached={} parent={:08X} stationParent={:08X} linkA={:08X} linkB={:08X} tick={} "
                  "station3D={} shipPose={} stationPose={}",
            home->GetFormID(), cell->GetFormID(), owner ? owner->GetFormID() : 0, partner ? partner->GetFormID() : 0,
            home->IsInSpace(true), docked, home->IsSpaceshipLanded(), home->Get3D(false) != nullptr,
            orbit.galaxy, orbit.space, orbit.attached, home->parentCell ? home->parentCell->GetFormID() : 0,
            station && station->parentCell ? station->parentCell->GetFormID() : 0,
            port(g_ends[0]), port(g_ends[1]), now, station && station->Get3D(false) != nullptr,
            placement(home.get()), placement(station));
        if (!docked || !partner || partner->GetFormID() != kEye || !owner || owner.get() != home.get() ||
            !cell->IsAttached() || g_ends[0].cell) {
            return;
        }
        RE::NiPointer<RE::TESObjectREFR> source;
        RE::NiPointer<RE::TESObjectREFR> destination;
        cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
            using enum RE::BSContainer::ForEachResult;
            if (ref && !ref->IsDisabled() && !ref->IsDeleted()) {
                const auto base = ref->GetBaseObject();
                Engine::DoorInfo info{};
                if (base && base->Is(RE::FormType::kDOOR) && Engine::InspectDoor(ref.get(), info) &&
                    info.destCellFormId == kHall) {
                    source = ref;
                    destination = Engine::ResolveLinkedDoor(info.linkedDoorHandle);
                    return kStop;
                }
            }
            return kContinue;
        });
        if (!source || !destination || !destination->parentCell || destination->parentCell->GetFormID() != kHall ||
            Engine::GetShipOfCell(destination->parentCell).get() != partner) {
            return;
        }
        for (auto* door : { source.get(), destination.get() }) {
            const auto pos = door->GetPosition();
            const auto rot = door->GetAngle();
            const bool ship = door == source.get();
            const auto direction = ship ? 1.f : -1.f;
            auto& end = g_ends[ship ? 0 : 1];
            end.port = door->GetFormID();
            end.cell = door->parentCell->GetFormID();
            end.yaw = std::remainder(rot.z + direction * std::numbers::pi_v<float> * .5f, 2.f * std::numbers::pi_v<float>);
            // Build back into the accessible passage. Leave the stock docking
            // hardware and the station's integral wall collision untouched.
            constexpr float kSetback = 4.6f;
            end.origin = { pos.x - kSetback * std::cos(rot.z), pos.y + kSetback * std::sin(rot.z), pos.z };
            REX::INFO("[Dock] port={:08X} ref={:08X} base={:08X} x={:.4f} y={:.4f} z={:.4f} yaw={:.6f} pitch={} roll={}",
                door->parentCell->GetFormID(), door->GetFormID(), door->GetBaseObject()->GetFormID(),
                pos.x, pos.y, pos.z, rot.z, rot.x, rot.y);
        }
    }
}
