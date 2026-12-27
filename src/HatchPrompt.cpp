#include "HatchPrompt.h"

#include "Config.h"
#include "EngineBindings.h"
#include "HatchPolicy.h"
#include "LadderHatch.h"

namespace OSF::Seamless::HatchPrompt
{
    namespace
    {
        constexpr auto kSkipText = "Jump through";

        // Only touched on the game thread. 0 except while the second button is being dealt with.
        std::uint32_t g_skippedDoorId{ 0u };

        // Empty in combat, for barred or non-hatch doors, and inside a ship that is not landed.
        [[nodiscard]] HatchPromptState InspectPrompt(const RE::TESObjectREFR& door)
        {
            const auto base = door.GetBaseObject();
            const auto cfg = ConfigManager::GetSingleton().Get();
            if (!base || !HasHatchClimb(base->GetFormID(), cfg.enabled, cfg.ship)) {
                return {};
            }
            const auto* const player = RE::PlayerCharacter::GetSingleton();
            if (!player || player->IsDead() || Engine::IsPlayerInCombat(player) || Engine::IsDoorBarred(door)) {
                return {};
            }
            if (const auto* const cell = player->parentCell; cell && cell->IsInterior()) {
                const auto ship = Engine::GetShipOfCell(cell);
                if (!ship || !ship->IsSpaceshipLanded() || ship->IsInSpace(true)) {
                    return {};
                }
            }
            return EvaluateHatchPrompt(base->GetFormID(), cfg.enabled, cfg.ship, LadderHatch::StateOf(door.GetFormID()));
        }

        // The game asks for one button after the other until there is none. Which key a button is on has to match its place
        // among them, or the HUD hides it again.
        struct FillButton
        {
            static bool Modified(
                void* listener, Engine::PromptButtonView* button, std::int8_t place, const RE::NiPointer<RE::TESObjectREFR>* target)
            {
                const auto key = static_cast<Engine::PromptKey>(place);
                if (Original(listener, button, place, target)) {
                    if (key == Engine::PromptKey::kActivate && target && *target) {
                        if (const auto prompt = InspectPrompt(**target); prompt.activateLabel) {
                            button->text.value = prompt.activateLabel;
                        }
                    }
                    return true;
                }
                if ((key != Engine::PromptKey::kReload && key != Engine::PromptKey::kJump) || !target || !*target ||
                    !InspectPrompt(**target).showJumpPrompt) {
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
                if (!door || !InspectPrompt(*door).showJumpPrompt) {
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
