#include "HatchPrompt.h"

#include "BayAirlock.h"
#include "Config.h"
#include "DockedAirlock.h"
#include "EngineBindings.h"
#include "HatchPolicy.h"
#include "LadderHatch.h"
#include "SettingsMenu.h"
#include "ShipTransitionController.h"

#include <mutex>
#include <string>
#include <utility>

namespace OSF::Seamless::HatchPrompt
{
    namespace
    {
        // Only touched on the game thread. 0 except while the second button is being dealt with.
        std::uint32_t g_skippedDoorId{ 0u };
        bool          g_wasBayInUse{ false };

        // What the HUD has at the door that the player last looked at. It asks for the buttons when they look at a door and
        // after they have pressed one, but not when something changes in between.
        struct ShownPrompt
        {
            const Engine::DoorPromptView* listener{ nullptr };
            std::uint32_t                 doorId{ 0u };
            HatchPromptState              prompt{};
        };
        std::mutex  g_shownMutex;
        ShownPrompt g_shown;

        // Empty in combat, for barred or non-hatch doors, and inside a ship that is not landed.
        [[nodiscard]] HatchPromptState InspectPrompt(const RE::TESObjectREFR& door)
        {
            const std::uint32_t doorId = door.GetFormID();
            const auto* const   player = RE::PlayerCharacter::GetSingleton();
            const auto* const   cell = player ? player->parentCell : nullptr;
            // On the way out the ramp is up at once.
            if (cell && !cell->IsInterior() && BayAirlock::IsRampRising(doorId)) {
                return { .activateLabel = PromptText::kRaisingRamp };
            }
            if (player) {
                const auto press = ShipTransitionController::GetSingleton().GetBayDoorPress(doorId, ToVec3(player->GetPosition()));
                if (press != BayDoorPress::kOtherDoor) {
                    return EvaluateOpenBayPrompt(press);
                }
            }
            const auto base = door.GetBaseObject();
            const auto cfg = ConfigManager::GetSingleton().Get();
            if (!base || !HasHatchClimb(base->GetFormID(), cfg.enabled, cfg.ship)) {
                return {};
            }
            if (!player || player->IsDead() || Engine::IsPlayerInCombat(player) || Engine::IsDoorBarred(door)) {
                return {};
            }
            if (cell && cell->IsInterior()) {
                const auto ship = Engine::GetShipOfCell(cell);
                if (!ship || !ship->IsSpaceshipLanded() || ship->IsInSpace(true)) {
                    return {};
                }
            }
            const bool isInAirlock = BayAirlock::Holds(doorId) && BayAirlock::IsSealed();
            return EvaluateHatchPrompt(base->GetFormID(), cfg.enabled, cfg.ship, LadderHatch::StateOf(doorId), isInAirlock);
        }

        // The other languages are in assets/translations.
        [[nodiscard]] std::string Say(PromptText text)
        {
            using SettingsMenu::Translate;
            switch (text) {
            case PromptText::kOpen:
                return Translate("open", "Open");
            case PromptText::kClose:
                return Translate("close", "Close");
            case PromptText::kClimb:
                return Translate("climb", "Climb");
            case PromptText::kJumpThrough:
                return Translate("jumpThrough", "Jump through");
            case PromptText::kLowerRamp:
                return Translate("lowerRamp", "Lower ramp");
            case PromptText::kRaisingRamp:
                return Translate("raisingRamp", "Raising ramp");
            case PromptText::kGameDefault:
                break;
            }
            return {};
        }

        void SetButton(Engine::PromptButtonView& button, std::int8_t place, PromptText text)
        {
            button.key.value = place;
            button.text.value = Say(text);
            button.canPress.value = true;
        }

        // Its place among the others stays taken.
        void Hide(Engine::PromptButtonView& button)
        {
            button.isEnabled.value = false;
            button.isVisible.value = false;
        }

        // The game asks for one button after the other until there is none. Which key a button is on has to match its place
        // among them, or the HUD hides it again.
        struct FillButton
        {
            static bool Modified(Engine::DoorPromptView* listener, Engine::PromptButtonView* button, std::int8_t place,
                const RE::NiPointer<RE::TESObjectREFR>* target)
            {
                const bool isFilled = Original(listener, button, place, target);
                const auto key = static_cast<Engine::PromptKey>(place);
                if (!target || !*target || key > Engine::PromptKey::kJump) {
                    return isFilled;
                }
                const auto& door = **target;
                if (key == Engine::PromptKey::kReload && DockedAirlock::IsInnerDoor(door.GetFormID())) {
                    // The way to the cockpit, which the game cannot make from between two vessels
                    if (isFilled) {
                        Hide(*button);
                    }
                    return isFilled;
                }
                const auto prompt = InspectPrompt(door);
                if (key == Engine::PromptKey::kActivate) {
                    if (isFilled && prompt.activateLabel != PromptText::kGameDefault) {
                        button->text.value = Say(prompt.activateLabel);
                    }
                    if (isFilled && prompt.hideActivate) {
                        Hide(*button);
                    }
                    std::scoped_lock lock{ g_shownMutex };
                    g_shown = { listener, door.GetFormID(), prompt };
                    return isFilled;
                }
                if (key == Engine::PromptKey::kReload && prompt.showLowerRamp) {
                    SetButton(*button, place, PromptText::kLowerRamp);
                    return true;
                }
                if (isFilled || !prompt.showJumpPrompt) {
                    return isFilled;
                }
                if (key == Engine::PromptKey::kReload) {
                    // Only the player's own ship has something here, which is the way to the cockpit.
                    button->key.value = place;
                    Hide(*button);
                } else {
                    SetButton(*button, place, PromptText::kJumpThrough);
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
                const bool isExtraKey = key == Engine::PromptKey::kReload || key == Engine::PromptKey::kJump;
                const auto door = isExtraKey && !isHeld ? Engine::ResolveLinkedDoor(listener->doorHandle) : nullptr;
                if (door && key == Engine::PromptKey::kReload && DockedAirlock::IsInnerDoor(door->GetFormID())) {
                    return true;
                }
                const auto prompt = door ? InspectPrompt(*door) : HatchPromptState{};
                if (key == Engine::PromptKey::kReload && prompt.showLowerRamp) {
                    LadderHatch::TurnBack(*RE::PlayerCharacter::GetSingleton());
                    return true;
                }
                if (key != Engine::PromptKey::kJump || !prompt.showJumpPrompt) {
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

    void OnFrame()
    {
        // Once more after the bay is shut or the airlock is done
        const bool isInUse = BayAirlock::IsActive() || ShipTransitionController::GetSingleton().IsWalkInBayOpen();
        if (!std::exchange(g_wasBayInUse, isInUse) && !isInUse) {
            return;
        }
        ShownPrompt shown{};
        {
            std::scoped_lock lock{ g_shownMutex };
            shown = g_shown;
        }
        const auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(shown.doorId);
        if (!door) {
            return;
        }
        const auto prompt = InspectPrompt(*door);
        if (prompt == shown.prompt) {
            return;
        }
        {
            // Asking once is enough. If the player looks elsewhere now, the HUD starts anew when they are back.
            std::scoped_lock lock{ g_shownMutex };
            if (g_shown.doorId == shown.doorId) {
                g_shown.prompt = prompt;
            }
        }
        Engine::RefreshDoorPrompt(shown.listener);
    }
}
