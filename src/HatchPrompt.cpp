#include "HatchPrompt.h"

#include "Config.h"
#include "EngineBindings.h"
#include "HatchPolicy.h"

namespace OSF::Seamless::HatchPrompt
{
    namespace
    {
        constexpr auto kSkipText = "Jump through";

        // Only touched on the game thread. 0 except while the second button is being dealt with.
        std::uint32_t g_skippedDoorId{ 0u };

        // In a fight nobody climbs anyway.
        [[nodiscard]] bool CanSkipClimb(const RE::TESObjectREFR& door)
        {
            const auto        base = door.GetBaseObject();
            const auto        cfg = ConfigManager::GetSingleton().Get();
            const auto* const player = RE::PlayerCharacter::GetSingleton();
            return base && HasJumpPrompt(base->GetFormID(), cfg.enabled, cfg.ship) && player && !Engine::IsPlayerInCombat(player) &&
                   !door.IsLocked();
        }

        // The game asks for one button after the other until there is none. Which key a button is on has to match its place
        // among them, or the HUD hides it again.
        struct FillButton
        {
            static bool Modified(
                void* listener, Engine::PromptButtonView* button, std::int8_t place, const RE::NiPointer<RE::TESObjectREFR>* target)
            {
                if (Original(listener, button, place, target)) {
                    return true;
                }
                const auto key = static_cast<Engine::PromptKey>(place);
                if ((key != Engine::PromptKey::kReload && key != Engine::PromptKey::kJump) || !target || !*target ||
                    !CanSkipClimb(**target)) {
                    return false;
                }
                button->key.value = place;
                if (key == Engine::PromptKey::kReload) {
                    // Only the player's own ship has something here, which is the way to the cockpit.
                    button->isEnabled.value = false;
                    button->isVisible.value = false;
                } else {
                    button->text.value = kSkipText;
                    button->canPress.value = true;
                }
                return true;
            }

            static inline REL::THookVFT Original{
                RE::VTABLE::HUDRolloverActivationDoorListener[0], Engine::Offsets::kDoorPromptFillButtonVtableSlot, Modified };
        };

        // On the game thread
        struct PressButton
        {
            static bool Modified(Engine::DoorPromptView* listener, Engine::PromptKey key, bool isHeld)
            {
                const auto door = key == Engine::PromptKey::kJump && !isHeld ? Engine::ResolveLinkedDoor(listener->doorHandle) : nullptr;
                if (!door || !CanSkipClimb(*door)) {
                    return Original(listener, key, isHeld);
                }
                // The game activates the door before it returns, so nothing is left behind.
                g_skippedDoorId = door->GetFormID();
                const REX::TScopeExit reset{ [] { g_skippedDoorId = 0u; } };
                return Original(listener, Engine::PromptKey::kActivate, false);
            }

            static inline REL::THookVFT Original{
                RE::VTABLE::HUDRolloverActivationDoorListener[0], Engine::Offsets::kDoorPromptPressButtonVtableSlot, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<FillButton, PressButton>();
    }

    bool IsClimbSkipped(std::uint32_t doorId)
    {
        return doorId != 0u && g_skippedDoorId == doorId;
    }
}
