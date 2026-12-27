#include "LandingRamp.h"

#include "Config.h"
#include "EngineBindings.h"

#include <algorithm>
#include <atomic>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace OSF::Seamless::LandingRamp
{
    namespace
    {
        struct RampBase
        {
            std::uint32_t      formId;
            RE::TESObjectACTI* toName;  // null if another mod has named it
        };

        // Written once, before there is a world
        std::vector<RampBase> g_rampBases;
        std::string           g_openText;
        std::string           g_shutText;
        RE::Setting*          g_reachSetting{ nullptr };

        std::atomic<bool> g_isInUse{ false };  // the prompt is on, and the player is on foot near their own landed ship

        [[nodiscard]] bool IsRampBase(std::uint32_t formId)
        {
            return std::ranges::contains(g_rampBases, formId, &RampBase::formId);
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

        [[nodiscard]] bool IsNearOwnShip()
        {
            constexpr float kNearMeters = 80.0f;  // from its middle

            auto* const player = RE::PlayerCharacter::GetSingleton();
            const auto  ship = FindOwnShip(player);
            return ship && player->GetPosition().GetDistance(ship->GetPosition()) <= kNearMeters;
        }

        // Only in memory, as nothing marks the form as changed.
        void NameRamps(bool isInUse)
        {
            static const RE::BSFixedStringCS name{ "Landing Ramp" };  // stays, so that nobody else is left with a name that is gone
            for (const auto& ramp : g_rampBases) {
                if (ramp.toName) {
                    ramp.toName->fullName = isInUse ? std::string_view{ name } : std::string_view{};
                }
            }
        }

        struct GetActivateText
        {
            static bool Modified(RE::TESObjectACTI* base, RE::TESObjectREFR* ref, RE::BSString* text, bool withName)
            {
                if (!ref || !IsRampBase(base->GetFormID()) || !IsOn()) {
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
            g_rampBases.push_back({ activator->GetFormID(), activator->fullName.empty() ? activator : nullptr });
        }
        REX::INFO("[Ramp] kinds={} open='{}' shut='{}' reach={}", g_rampBases.size(), g_openText, g_shutText, g_reachSetting != nullptr);
    }

    void OnFrame()
    {
        const bool isInUse = !g_rampBases.empty() && IsOn() && IsNearOwnShip();
        if (g_isInUse.exchange(isInUse) != isInUse) {
            NameRamps(isInUse);
        }
    }

    Kind Classify(std::uint32_t handle)
    {
        if (handle == 0u || g_rampBases.empty()) {
            return Kind::kNone;
        }
        const auto ref = Engine::ResolveLinkedDoor(handle);
        const auto base = ref ? ref->GetBaseObject() : nullptr;
        if (!base || !IsRampBase(base->GetFormID()) || !IsOn()) {
            return Kind::kNone;
        }
        const auto ship = FindOwnShip(RE::PlayerCharacter::GetSingleton());
        return ship && Engine::GetShipOfOutsidePart(*ref) == ship.get() ? Kind::kOwn : Kind::kBarred;
    }

    RE::Setting* FindReachToExtend()
    {
        return g_isInUse ? g_reachSetting : nullptr;
    }
}
