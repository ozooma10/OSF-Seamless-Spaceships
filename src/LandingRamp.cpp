#include "LandingRamp.h"

#include "Config.h"
#include "EngineBindings.h"

#include <algorithm>
#include <format>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace OSF::Seamless::LandingRamp
{
    namespace
    {
        struct Ramp
        {
            std::uint32_t formId;
            Vec3          pos;
        };

        // Written once, before there is a world
        std::vector<std::uint32_t> g_rampBaseIds;
        std::string                g_openText;
        std::string                g_shutText;
        RE::Setting*               g_reachSetting{ nullptr };

        // For the game thread: the ramps of the ship that was landed near the player last
        std::uint32_t              g_shipId{ 0u };
        std::vector<std::uint32_t> g_rampIds;
        double                     g_lastCheckMs{ 0.0 };
        double                     g_lastSearchMs{ 0.0 };

        // The ones the player can use now
        std::mutex        g_usableMutex;
        std::vector<Ramp> g_usable;

        [[nodiscard]] bool IsRamp(RE::TESObjectREFR& ref)
        {
            const auto base = ref.GetBaseObject();
            return base && std::ranges::contains(g_rampBaseIds, base->GetFormID());
        }

        [[nodiscard]] bool IsUsableId(std::uint32_t formId)
        {
            std::scoped_lock lock{ g_usableMutex };
            return std::ranges::contains(g_usable, formId, &Ramp::formId);
        }

        // The player's own ship, when it is on the ground near them and they are outside.
        [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> FindLandedShip(RE::PlayerCharacter* player)
        {
            constexpr float kNearShipMeters = 80.0f;  // from its middle

            if (Engine::IsWorldGoingAway() || !player || !player->parentCell || player->parentCell->IsInterior()) {
                return nullptr;
            }
            const auto  ship = Engine::GetPlayerHomeShipSafe(player);
            auto* const world = player->parentCell->cellWorldspace;
            if (!ship || !world || !Engine::IsShipStillLanded(ship->GetFormID()) || ship->IsSpaceshipDocked() ||
                ship->GetParentWorldSpace() != world || player->GetPosition().GetDistance(ship->GetPosition()) > kNearShipMeters) {
                return nullptr;
            }
            return ship;
        }

        [[nodiscard]] std::vector<Ramp> FindUsableRamps(double nowMs)
        {
            constexpr double kSearchAgainMs = 3000.0;  // the ship can still be loading, or have no ramp

            auto* const player = RE::PlayerCharacter::GetSingleton();
            const auto  ship = FindLandedShip(player);
            if (!ship) {
                return {};
            }

            const auto isRampOfShip = [&](RE::TESObjectREFR* ref) {
                return ref && !ref->IsDisabled() && !ref->IsDeleted() && ref->parentCell && IsRamp(*ref) &&
                       Engine::GetShipOfOutsidePart(*ref) == ship.get();
            };

            // The Ship Builder can replace the ramp while the ship stands there.
            std::vector<Ramp> ramps;
            for (const auto rampId : g_rampIds) {
                auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(rampId);
                if (isRampOfShip(ref)) {
                    ramps.push_back({ rampId, ToVec3(ref->GetPosition()) });
                }
            }
            const bool isSameShip = g_shipId == ship->GetFormID() && ramps.size() == g_rampIds.size();
            if (isSameShip && (!ramps.empty() || nowMs - g_lastSearchMs < kSearchAgainMs)) {
                return ramps;
            }

            // Asking for the ship of a part takes a lock, so that waits until the one of the cell is free again.
            std::vector<RE::NiPointer<RE::TESObjectREFR>> found;
            for (auto* const cell : Engine::CollectLandedShipCells(ship.get(), player->parentCell->cellWorldspace, player->parentCell)) {
                cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                    if (ref && IsRamp(*ref)) {
                        found.push_back(ref);
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }

            g_lastSearchMs = nowMs;
            g_shipId = ship->GetFormID();
            g_rampIds.clear();
            ramps.clear();
            for (const auto& ref : found) {
                if (isRampOfShip(ref.get()) && !std::ranges::contains(g_rampIds, ref->GetFormID())) {
                    g_rampIds.push_back(ref->GetFormID());
                    ramps.push_back({ ref->GetFormID(), ToVec3(ref->GetPosition()) });
                }
            }
            if (!ramps.empty()) {
                REX::INFO("[Ramp] Ship 0x{:08X} has ramp 0x{:08X}, ramps={}", g_shipId, ramps.front().formId, ramps.size());
            }
            return ramps;
        }

        struct GetActivateText
        {
            static bool Modified(RE::TESObjectACTI* base, RE::TESObjectREFR* ref, RE::BSString* text, bool withName)
            {
                if (g_rampBaseIds.empty() || !ref || !IsUsableId(ref->GetFormID())) {
                    return Original(base, ref, text, withName);
                }
                const auto& verb = OpensWhenUsed(Engine::GetDoorOpenState(ref)) ? g_openText : g_shutText;
                const auto* name = withName ? ref->GetDisplayFullName() : nullptr;
                text->Assign(name ? std::format("{}\n{}", name, verb).c_str() : verb.c_str());
                return true;
            }

            static inline REL::THookVFT Original{ RE::VTABLE::TESObjectACTI[2], Engine::Offsets::kActiGetActivateTextVtableSlot, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<GetActivateText>();
    }

    void OnDataLoaded()
    {
        constexpr RE::TESFormID kShipRampKeyword = 0x0023E014;
        constexpr RE::TESFormID kStarbornWing = 0x0032AA4C;  // has that keyword too, as it moves whenever a ramp would

        const auto& cfg = ConfigManager::GetSingleton().Get();
        auto* const data = RE::TESDataHandler::GetSingleton();
        auto* const settings = RE::GameSettingCollection::GetSingleton();
        auto* const keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(kShipRampKeyword);
        if (!cfg.enabled || !cfg.ship.landingRampPrompt || !data || !settings || !keyword) {
            return;
        }

        // The game's own words, in the player's language
        g_openText = settings->GetSetting<std::string_view>("sOpen", "Open");
        g_shutText = settings->GetSetting<std::string_view>("sClose", "Close");
        g_reachSetting = Engine::FindCrosshairReachSetting();

        const auto&              activators = data->formArrays[std::to_underlying(RE::FormType::kACTI)];
        const RE::BSAutoReadLock lock{ activators.lock };
        for (const auto& form : activators.formArray) {
            auto* const activator = form ? form->As<RE::TESObjectACTI>() : nullptr;
            if (!activator || activator->GetFormID() == kStarbornWing || !activator->HasKeyword(keyword)) {
                continue;
            }
            // Only in memory, as nothing marks the form as changed. Another mod may have named it already.
            if (activator->fullName.empty()) {
                activator->fullName = "Landing Ramp";
            }
            g_rampBaseIds.push_back(activator->GetFormID());
        }
        REX::INFO("[Ramp] kinds={} open='{}' shut='{}' reach={}", g_rampBaseIds.size(), g_openText, g_shutText, g_reachSetting != nullptr);
    }

    void OnFrame(double nowMs)
    {
        constexpr double kCheckEveryMs = 250.0;

        if (g_rampBaseIds.empty() || nowMs - g_lastCheckMs < kCheckEveryMs) {
            return;
        }
        g_lastCheckMs = nowMs;
        auto             usable = FindUsableRamps(nowMs);
        std::scoped_lock lock{ g_usableMutex };
        g_usable = std::move(usable);
    }

    void Forget()
    {
        std::scoped_lock lock{ g_usableMutex };
        g_usable.clear();
    }

    bool IsUsable(std::uint32_t handle)
    {
        const auto ref = Engine::ResolveLinkedDoor(handle);
        return ref && IsUsableId(ref->GetFormID());
    }

    bool IsOffLimits(std::uint32_t handle)
    {
        if (g_rampBaseIds.empty() || handle == 0u) {
            return false;
        }
        const auto ref = Engine::ResolveLinkedDoor(handle);
        return ref && IsRamp(*ref) && !IsUsableId(ref->GetFormID());
    }

    RE::Setting* FindReachToExtend(Vec3 viewPos, Vec3 viewDir)
    {
        constexpr float kRampRadiusMeters = 8.5f;    // around its hinge, open or shut
        constexpr float kCameraBehindMeters = 8.0f;  // the player, at most

        std::scoped_lock lock{ g_usableMutex };
        const bool       looksAtRamp = std::ranges::any_of(g_usable, [&](const Ramp& ramp) {
            return IsViewNear(viewPos, viewDir, ramp.pos, kRampRadiusMeters, kReachMeters + kCameraBehindMeters);
        });
        return looksAtRamp ? g_reachSetting : nullptr;
    }
}
