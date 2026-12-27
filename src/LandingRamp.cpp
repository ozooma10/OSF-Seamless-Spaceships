#include "LandingRamp.h"

#include "Config.h"
#include "EngineBindings.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>
#include <vector>

namespace OSF::Seamless::LandingRamp
{
    namespace
    {
        struct RampBase
        {
            std::uint32_t formId;
            bool          isNamedHere;  // not by another mod
        };

        // Written once, before there is a world
        std::vector<RampBase> g_rampBases;
        std::string           g_openText;
        std::string           g_shutText;
        RE::Setting*          g_reachSetting{ nullptr };

        [[nodiscard]] const RampBase* FindRampBase(std::uint32_t formId)
        {
            const auto found = std::ranges::find(g_rampBases, formId, &RampBase::formId);
            return found != g_rampBases.end() ? &*found : nullptr;
        }

        [[nodiscard]] bool IsOn()
        {
            const auto cfg = ConfigManager::GetSingleton().Get();
            return cfg.enabled && cfg.ship.landingRampPrompt;
        }

        // The player's own ship, when it is on the ground and they are outside in the same world.
        [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> FindOwnShip(RE::PlayerCharacter* player)
        {
            if (!player || !player->parentCell || player->parentCell->IsInterior()) {
                return nullptr;
            }
            auto ship = Engine::GetPlayerHomeShipSafe(player);
            if (!ship || !Engine::IsShipStillLanded(ship->GetFormID()) ||
                ship->GetParentWorldSpace() != player->parentCell->cellWorldspace) {
                return nullptr;
            }
            return ship;
        }

        struct GetActivateText
        {
            static bool Modified(RE::TESObjectACTI* base, RE::TESObjectREFR* ref, RE::BSString* text, bool withName)
            {
                if (!ref || !FindRampBase(base->GetFormID()) || !IsOn()) {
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
        constexpr RE::TESFormID kShipRampKeyword = 0x0023E014;  // ShipRampKeyword
        constexpr RE::TESFormID kStarbornWing = 0x0032AA4C;     // StarbornShipExtWingHelper, has that keyword too, as it moves whenever a ramp would

        auto* const data = RE::TESDataHandler::GetSingleton();
        auto* const settings = RE::GameSettingCollection::GetSingleton();
        auto* const keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(kShipRampKeyword);
        if (!data || !settings || !keyword) {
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
            // Only in memory, as nothing marks the form as changed. Another mod may have named it already. This is done with
            // the prompt off as well, as the player can turn it on later. Classify keeps the ramp out of reach until then.
            const bool isNamedHere = activator->fullName.empty();
            if (isNamedHere) {
                activator->fullName = "Landing Ramp";
            }
            g_rampBases.push_back({ activator->GetFormID(), isNamedHere });
        }
        REX::INFO("[Ramp] kinds={} open='{}' shut='{}' reach={}", g_rampBases.size(), g_openText, g_shutText, g_reachSetting != nullptr);
    }

    Kind Classify(std::uint32_t handle)
    {
        if (handle == 0u || g_rampBases.empty()) {
            return Kind::kNone;
        }
        const auto        ref = Engine::ResolveLinkedDoor(handle);
        const auto        base = ref ? ref->GetBaseObject() : nullptr;
        const auto* const ramp = base ? FindRampBase(base->GetFormID()) : nullptr;
        if (!ramp) {
            return Kind::kNone;
        }
        if (!IsOn()) {
            return ramp->isNamedHere ? Kind::kBarred : Kind::kNone;
        }
        const auto ship = FindOwnShip(RE::PlayerCharacter::GetSingleton());
        return ship && Engine::GetShipOfOutsidePart(*ref) == ship.get() ? Kind::kOwn : Kind::kBarred;
    }

    RE::Setting* FindReachToExtend()
    {
        constexpr float kNearShipMeters = 80.0f;  // from its middle

        if (g_rampBases.empty() || !IsOn()) {
            return nullptr;
        }
        auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto  ship = FindOwnShip(player);
        return ship && player->GetPosition().GetDistance(ship->GetPosition()) <= kNearShipMeters ? g_reachSetting : nullptr;
    }
}
