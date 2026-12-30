#pragma once
#include "Orbit.h"

#include <array>
#include <atomic>
#include <cmath>
#include <format>
#include <numbers>
#include <string>
#include <vector>

// Only used by the disposable docked fixture. Resolve both ends through the
// current home ship, never through a recorded FF reference or a fixed port.
namespace Dock
{
    namespace Engine = OSF::Seamless::Engine;

    inline bool g_enabled{};

    struct End
    {
        RE::TESFormID vessel{};
        RE::TESFormID port{};
        RE::TESFormID cell{};
        RE::TESFormID exterior{};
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

    // The survey owns these IDs until Mount publishes the completed pair.
    // They stay immutable for the rest of the single-run fixture.
    inline std::array<End, 2> g_ends{};
    inline RE::TESFormID g_galaxy{};
    inline std::atomic<bool> g_mounted{};

    inline bool MatchesPair(const RE::TESObjectREFR* home, const RE::TESObjectREFR* partner)
    {
        return home && partner && home->GetFormID() == g_ends[0].vessel && partner->GetFormID() == g_ends[1].vessel &&
               !home->IsDisabled() && !home->IsDeleted() && !partner->IsDisabled() && !partner->IsDeleted();
    }

    inline bool OrbitAttached(const Orbit::State& orbit)
    {
        return orbit.attached && orbit.galaxy == g_galaxy;
    }

    inline RE::NiPointer<RE::TESObjectREFR> LinkedDoor(RE::TESObjectREFR* door)
    {
        const auto* extra = door && door->extraDataList ? door->extraDataList->GetByType<RE::ExtraTeleport>() : nullptr;
        return extra && extra->teleportData ? extra->teleportData->linkedDoor.get() : nullptr;
    }

    inline bool IsDoor(const RE::TESObjectREFR* ref)
    {
        if (!ref || !ref->parentCell || ref->IsDisabled() || ref->IsDeleted()) {
            return false;
        }
        const auto base = ref->GetBaseObject();
        return base && base->Is(RE::FormType::kDOOR);
    }

    inline bool PortsMatch()
    {
        for (std::size_t i = 0; i < g_ends.size(); ++i) {
            const auto& end = g_ends[i];
            auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(end.port);
            if (!IsDoor(door) || door->parentCell->GetFormID() != end.cell) {
                return false;
            }
            const auto owner = Engine::GetShipOfCell(door->parentCell);
            const auto linked = LinkedDoor(door);
            if (!owner || owner->GetFormID() != end.vessel || !linked || linked->GetFormID() != g_ends[1 - i].port) {
                return false;
            }
        }
        return true;
    }

    inline bool IsEndpoint(RE::TESFormID cell, RE::TESFormID room)
    {
        if (g_mounted.load()) {
            return cell == g_ends[0].cell || cell == g_ends[1].cell;
        }
        return room && (cell == room - 2 || cell == room - 1);
    }

    inline RE::NiPoint3 Local(RE::TESFormID cell, const RE::NiPoint3& pos)
    {
        if (!g_mounted.load()) {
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
        REX::INFO("[Dock] mounted={:08X} x={:.4f} y={:.4f} z={:.4f} yaw={:.6f} vessel={:08X} exterior={:08X}",
            end.cell, end.origin.x, end.origin.y, end.origin.z, end.yaw, end.vessel, end.exterior);
        return true;
    }

    inline void Mount(RE::PlayerCharacter& player, RE::TESFormID index)
    {
        const auto home = Engine::GetPlayerHomeShipSafe(&player);
        const auto* partner = home && home->IsSpaceshipDocked() ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
        const auto orbit = Orbit::Observe();
        if (!MatchesPair(home.get(), partner) || !home->IsInSpace(true) || home->IsSpaceshipLanded() ||
            !OrbitAttached(orbit) || !orbit.space || !g_ends[0].exterior || !g_ends[1].exterior ||
            !home->parentCell || home->parentCell->GetFormID() != g_galaxy ||
            !partner->parentCell || partner->parentCell->GetFormID() != g_ends[1].exterior ||
            g_ends[0].cell != player.parentCell->GetFormID() || !PortsMatch()) {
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
            g_mounted = true;
        }
    }

    // Preload via the ship's own loader while the player is still approaching.
    // A generic preload can produce a loaded cell with no ship modules.
    [[nodiscard]] inline bool PrepareDestination(bool fromShip)
    {
        const auto& origin = g_ends[fromShip ? 0 : 1];
        const auto& destination = g_ends[fromShip ? 1 : 0];
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->parentCell || player->parentCell->GetFormID() != origin.cell) {
            return false;
        }
        const auto home = Engine::GetPlayerHomeShipSafe(player);
        auto* partner = home && home->IsSpaceshipDocked() ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
        auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(destination.cell);
        auto* target = fromShip ? partner : home.get();
        if (!cell || !MatchesPair(home.get(), partner) || !home->IsInSpace(true) ||
            !OrbitAttached(Orbit::Observe()) || !PortsMatch() || Engine::GetShipOfCell(cell).get() != target) {
            REX::ERROR("[Dock] Destination is no longer docked");
            return false;
        }
        if (!Engine::CellHasMountedSubScene(cell) && !Engine::AttachSpaceshipInteriorCell(target)) {
            REX::ERROR("[Dock] Cannot prepare {:08X}", cell->GetFormID());
            return false;
        }
        REX::INFO("[Dock] Prepared {:08X}", cell->GetFormID());
        return true;
    }

    // Discover one reciprocal boarding path into the current partner's interior.
    // Multiple matches would make the choice of passage ambiguous.
    inline void FindPorts(RE::TESObjectCELL& cell, const RE::TESObjectREFR& home,
        const RE::TESObjectREFR& partner, RE::TESFormID galaxy)
    {
        // Resolve links and cell ownership outside the source cell's read lock.
        std::vector<RE::NiPointer<RE::TESObjectREFR>> doors;
        cell.ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
            if (IsDoor(ref.get()) && ref->parentCell == &cell) {
                doors.push_back(ref);
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });
        RE::TESObjectREFR* source = nullptr;
        RE::NiPointer<RE::TESObjectREFR> destination;
        for (const auto& ref : doors) {
            const auto linked = LinkedDoor(ref.get());
            if (!IsDoor(linked.get()) || linked->parentCell == &cell || !linked->parentCell->IsInterior() ||
                LinkedDoor(linked.get()) != ref || Engine::GetShipOfCell(linked->parentCell).get() != &partner) {
                continue;
            }
            if (source) {
                REX::ERROR("[Dock] Ambiguous boarding doors to {:08X}", partner.GetFormID());
                return;
            }
            source = ref.get();
            destination = linked;
        }
        if (!source) {
            return;
        }
        g_galaxy = galaxy;
        for (auto* door : { source, destination.get() }) {
            const auto pos = door->GetPosition();
            const auto rot = door->GetAngle();
            const bool ship = door == source;
            const auto direction = ship ? 1.f : -1.f;
            auto& end = g_ends[ship ? 0 : 1];
            end.vessel = (ship ? home : partner).GetFormID();
            end.port = door->GetFormID();
            end.cell = door->parentCell->GetFormID();
            end.yaw = std::remainder(rot.z + direction * std::numbers::pi_v<float> * .5f, 2.f * std::numbers::pi_v<float>);
            // Build back into the accessible passage. Leave the stock docking
            // hardware and the station's integral wall collision untouched.
            constexpr float kSetback = 4.6f;
            end.origin = { pos.x - kSetback * std::cos(rot.z), pos.y + kSetback * std::sin(rot.z), pos.z };
            REX::INFO("[Dock] port={:08X} ref={:08X} base={:08X} x={:.4f} y={:.4f} z={:.4f} yaw={:.6f} pitch={} roll={} vessel={:08X} peer={:08X}",
                end.cell, end.port, door->GetBaseObject()->GetFormID(), pos.x, pos.y, pos.z, rot.z, rot.x, rot.y,
                end.vessel, (ship ? destination.get() : source)->parentCell->GetFormID());
        }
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
        auto* partner = Engine::GetDockedPartnerShipRef(home.get());
        auto* cell = player.parentCell;
        const auto owner = cell->IsInterior() ? Engine::GetShipOfCell(cell) : nullptr;
        const auto orbit = Orbit::Observe();
        // Keep observing the original exterior and both doors after undocking.
        auto* station = g_ends[1].vessel ? RE::TESForm::LookupByID<RE::TESObjectREFR>(g_ends[1].vessel) : partner;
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
            const auto linked = LinkedDoor(door);
            return linked ? linked->GetFormID() : 0;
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
        if (g_mounted.load() || !docked || !partner || partner == home.get() || partner->IsDisabled() || partner->IsDeleted() ||
            !owner || !cell->IsAttached() || !orbit.attached || !orbit.space || !orbit.galaxy) {
            return;
        }
        if (!g_ends[0].cell && owner == home) {
            FindPorts(*cell, *home, *partner, orbit.galaxy);
        }
        if (!MatchesPair(home.get(), partner) || orbit.galaxy != g_galaxy ||
            !owner->parentCell || owner->parentCell->GetFormID() != g_galaxy) {
            return;
        }
        // Stock boarding puts the occupied vessel in GalaxyCell. Learn each
        // vessel's exterior parent from the opposite endpoint before mounting.
        const bool aboard = owner == home;
        const auto& occupied = g_ends[aboard ? 0 : 1];
        auto& other = g_ends[aboard ? 1 : 0];
        const auto* exterior = (aboard ? partner : home.get())->parentCell;
        if (!other.exterior && occupied.vessel == owner->GetFormID() && occupied.cell == cell->GetFormID() &&
            exterior && exterior->GetFormID() != g_galaxy && PortsMatch()) {
            other.exterior = exterior->GetFormID();
        }
    }
}
