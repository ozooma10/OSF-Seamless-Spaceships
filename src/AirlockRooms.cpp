#include "AirlockRooms.h"

#include "EngineBindings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <ranges>
#include <string_view>
#include <utility>

namespace OSF::Seamless::AirlockRooms
{
    namespace
    {
        constexpr std::uint32_t kLocalIdBits = 0xFFFu;

        // The form ID of the chamber. 0 without the plugin, and after ForgetPlugin until FindPlugin has looked again. All IDs of a
        // light plugin differ in the last three digits only.
        std::atomic<std::uint32_t> g_chamberId{ 0u };

        [[nodiscard]] std::uint32_t ToFormId(std::uint32_t localFormId) noexcept
        {
            return (g_chamberId.load() & ~kLocalIdBits) | localFormId;
        }

        [[nodiscard]] std::optional<AirlockSide> FindSide(const std::array<std::uint32_t, 2>& localIds, std::uint32_t formId) noexcept
        {
            if (!IsPart(formId)) {
                return std::nullopt;
            }
            const auto found = std::ranges::find(localIds, formId & kLocalIdBits);
            return found != localIds.end() ? std::optional{ static_cast<AirlockSide>(found - localIds.begin()) } : std::nullopt;
        }

        [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> FindPart(const AirlockPart& part)
        {
            RE::NiPointer<RE::TESObjectREFR> ref{ RE::TESForm::LookupByID<RE::TESObjectREFR>(ToFormId(part.localFormId)) };
            return ref && !ref->IsDeleted() && ref->GetBaseObject() ? ref : nullptr;
        }

        [[nodiscard]] RE::TESObjectCELL* FindHoldingCell(AirlockSide side)
        {
            return RE::TESForm::LookupByID<RE::TESObjectCELL>(ToFormId(AirlockPlugin::kHoldingCells[std::to_underlying(side)]));
        }

        [[nodiscard]] AirlockPart PlaceIn(const AirlockFrame& room, const AirlockPart& part)
        {
            return { part.localFormId, room.ToWorld(part.pos), part.yaw + room.yaw };
        }

        // A ref keeps the numbers it was given, whether or not its 3D has loaded.
        [[nodiscard]] bool IsRefAt(const RE::TESObjectREFR& ref, const AirlockPart& place, const RE::TESObjectCELL& cell)
        {
            constexpr float kTolerance = 0.001f;
            const auto      angle = ref.GetAngle();
            return ref.parentCell == &cell && ref.GetPosition().GetDistance(ToNiPoint3(place.pos)) <= kTolerance &&
                   std::fabs(angle.x) <= kTolerance && std::fabs(angle.y) <= kTolerance &&
                   std::fabs(WrapAnglePi(angle.z - place.yaw)) <= kTolerance;
        }

        [[nodiscard]] bool MoveTo(RE::TESObjectREFR& ref, const AirlockPart& place, RE::TESObjectCELL& cell)
        {
            return Engine::MoveRefInto(ref, place.pos, place.yaw, cell) && IsRefAt(ref, place, cell);
        }

        // Two doors that lead to each other through the chamber.
        [[nodiscard]] bool AreLinked(RE::TESObjectREFR& door, const RE::TESObjectREFR& other)
        {
            Engine::DoorInfo info{};
            return Engine::InspectDoor(&door, info) && IsChamber(info.transitionCell) &&
                   Engine::ResolveLinkedDoor(info.linkedDoorHandle).get() == &other;
        }
    }

    bool FindPlugin()
    {
        g_chamberId = Engine::ResolvePluginFormId(AirlockPlugin::kFileName, AirlockPlugin::kChamber, RE::FormType::kCELL);
        return HasPlugin();
    }

    void ForgetPlugin() noexcept
    {
        g_chamberId = 0u;
    }

    bool HasPlugin() noexcept
    {
        return g_chamberId.load() != 0u;
    }

    bool IsPart(std::uint32_t formId) noexcept
    {
        const auto chamberId = g_chamberId.load();
        return chamberId != 0u && ((formId ^ chamberId) & ~kLocalIdBits) == 0u;
    }

    bool IsChamber(const RE::TESObjectCELL* cell) noexcept
    {
        const auto chamberId = g_chamberId.load();
        return chamberId != 0u && cell && cell->GetFormID() == chamberId;
    }

    std::uint32_t GetOuterDoorId(AirlockSide side) noexcept
    {
        return ToFormId(AirlockPlugin::kOuterDoors[std::to_underlying(side)]);
    }

    std::optional<AirlockSide> FindOuterDoor(std::uint32_t doorId) noexcept
    {
        return FindSide(AirlockPlugin::kOuterDoors, doorId);
    }

    std::optional<AirlockSide> FindInnerDoor(std::uint32_t doorId) noexcept
    {
        return FindSide(AirlockPlugin::kInnerDoors, doorId);
    }

    bool Check()
    {
        bool isComplete = true;
        for (const auto side : { AirlockSide::kShip, AirlockSide::kStation }) {
            isComplete = isComplete && FindHoldingCell(side);
            for (const auto& part : AirlockPlugin::PartsOf(side)) {
                if (const auto ref = FindPart(part); !ref || ref->IsDisabled()) {
                    REX::ERROR("[DockedAirlock] Part 0x{:08X} is missing", ToFormId(part.localFormId));
                    isComplete = false;
                }
            }
        }
        if (!isComplete) {
            return false;
        }
        auto* const shipDoor = RE::TESForm::LookupByID<RE::TESObjectREFR>(GetOuterDoorId(AirlockSide::kShip));
        auto* const stationDoor = RE::TESForm::LookupByID<RE::TESObjectREFR>(GetOuterDoorId(AirlockSide::kStation));
        if (!AreLinked(*shipDoor, *stationDoor) || !AreLinked(*stationDoor, *shipDoor)) {
            REX::ERROR("[DockedAirlock] The two outer doors do not lead through the chamber. Is bAllowTransitionCells off in an INI?");
            return false;
        }
        return true;
    }

    bool IsAt(const AirlockFrame& room, const RE::TESObjectCELL& cell)
    {
        return std::ranges::all_of(AirlockPlugin::PartsOf(room.side), [&](const AirlockPart& part) {
            const auto ref = FindPart(part);
            return ref && !ref->IsDisabled() && IsRefAt(*ref, PlaceIn(room, part), cell);
        });
    }

    bool IsLoadedAt(const AirlockFrame& room, const RE::TESObjectCELL& cell)
    {
        return IsAt(room, cell) && std::ranges::all_of(AirlockPlugin::PartsOf(room.side), [](const AirlockPart& part) {
            const auto ref = FindPart(part);
            const auto base = ref ? ref->GetBaseObject() : nullptr;
            return base && (ref->Get3D(false) || (!base->Is(RE::FormType::kDOOR) && !base->Is(RE::FormType::kSTAT)));
        });
    }

    bool PutAt(const AirlockFrame& room, RE::TESObjectCELL& cell)
    {
        const auto parts = AirlockPlugin::PartsOf(room.side);
        const bool isPut = cell.IsInterior() && std::ranges::all_of(parts, [&](const AirlockPart& part) {
            const auto ref = FindPart(part);
            if (ref && MoveTo(*ref, PlaceIn(room, part), cell)) {
                return true;
            }
            REX::ERROR("[DockedAirlock] Could not put part 0x{:08X} into cell 0x{:08X}", ToFormId(part.localFormId), cell.GetFormID());
            return false;
        });
        if (!isPut) {
            (void)Stow(room.side);
        }
        return isPut;
    }

    bool Stow(AirlockSide side)
    {
        // What the move below writes down for the next save: a new position and a new cell.
        constexpr std::uint32_t kMoved = 0x2u | 0x8u;

        auto* const holdingCell = FindHoldingCell(side);
        if (!holdingCell) {
            return false;
        }
        bool isStowed = true;
        // The outer door first, and all the others even if one stays.
        for (const auto& part : AirlockPlugin::PartsOf(side) | std::views::reverse) {
            const auto ref = FindPart(part);
            // As the game rebuilds a ship it deletes what is in there, and then there is nothing left to put back.
            if (!ref || IsRefAt(*ref, part, *holdingCell)) {
                continue;
            }
            if (!MoveTo(*ref, part, *holdingCell)) {
                REX::ERROR("[DockedAirlock] Part 0x{:08X} does not go back", ToFormId(part.localFormId));
                isStowed = false;
                continue;
            }
            // It is where the plugin has it, so nothing about it has to go into a save. Never before that: loading the save
            // would then leave it in the vessel.
            ref->RemoveChange(kMoved);
        }
        return isStowed;
    }
}
