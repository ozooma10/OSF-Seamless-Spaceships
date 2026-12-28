#include "EngineBindings.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace OSF::Seamless::Engine
{
    namespace
    {
        constexpr std::uint32_t kBreathableAir = 0x0023C7B8u;     // ENV_CND_InBreathableAtmosphere_Any
        constexpr std::uint32_t kExtremePlanet = 0x00047878u;     // ENV_CND_OnExtremePlanet
        constexpr std::uint32_t kHazardousWeather = 0x0011F38Bu;  // ENV_CND_InHazardousWeather
        constexpr std::uint32_t kAirlockQuest = 0x00046617u;      // SQ_Airlock
        constexpr std::uint32_t kInsideAirlock = 0x00046614u;     // ENV_Actor_InAirlockInterior

        // Everything outdoors around a landed ship. The cells hold a read lock during the visit, so only look and take notes.
        template <class Visit>
        void VisitAroundShip(const RE::TESObjectREFR& center, float radius, RE::TESObjectREFR* ship, Visit visit)
        {
            auto* const cell = center.parentCell;
            if (!cell || cell->IsInterior()) {
                return;
            }
            const auto          pos = center.GetPosition();
            const RE::NiPoint3A origin{ pos.x, pos.y, pos.z };
            for (const auto* const nearbyCell : CollectLandedShipCells(ship, cell->cellWorldspace, cell)) {
                nearbyCell->ForEachReferenceInRange(origin, radius, [&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                    if (!ref->IsDisabled() && !ref->IsDeleted()) {
                        visit(*ref);
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }
        }

        // CommonLibSF only has the check of a single condition, without the rules for combining them.
        [[nodiscard]] bool IsConditionTrue(std::uint32_t formId, RE::TESObjectREFR& subject)
        {
            using isTrue_t = bool (*)(const RE::TESCondition*, RE::ConditionCheckParams*);
            static REL::Relocation<isTrue_t> isTrue{ REL::ID(IDs::ConditionIsTrue) };

            const auto* const form = RE::TESForm::LookupByID<RE::BGSConditionForm>(formId);
            if (!form) {
                REX::ERROR("[Airlock] Condition 0x{:08X} is missing", formId);
                return false;
            }
            RE::ConditionCheckParams params{};
            params.actionRef.reset(&subject);
            params.targetRef.reset(&subject);
            params.scopeQuest = form->quest;
            return isTrue(&form->conditions, &params);
        }

        [[nodiscard]] bool IsBayRampNear(const RE::TESObjectREFR& ref, RE::TESObjectREFR* ship)
        {
            constexpr float kInsideBayMeters = 8.0f;
            bool            isNear = false;
            VisitAroundShip(ref, kInsideBayMeters, ship, [&](RE::TESObjectREFR& other) {
                const auto base = other.GetBaseObject();
                isNear = isNear || (base && IsBayRamp(base->GetFormID()));
            });
            return isNear;
        }
    }

    std::optional<BayRamp> FindBayRamp(
        const RE::TESObjectREFR& outsideDoor, RE::TESObjectREFR* ship, const RE::PlayerCharacter& player)
    {
        constexpr float kReachMeters = 14.0f;  // up to the far end of the longest ramp

        const auto doorBase = outsideDoor.GetBaseObject();
        if (!doorBase) {
            return std::nullopt;
        }

        const Vec3                                  doorPos = ToVec3(outsideDoor.GetPosition());
        const BayRampSpec*                          spec = nullptr;
        std::uint32_t                               rampId = 0u;
        Vec3                                        rampPos{};
        std::vector<std::pair<std::uint32_t, Vec3>> actors;
        VisitAroundShip(outsideDoor, kReachMeters, ship, [&](RE::TESObjectREFR& ref) {
            const Vec3 pos = ToVec3(ref.GetPosition());
            if (const auto* const actor = ref.As<RE::Actor>()) {
                if (!actor->IsDead()) {
                    actors.emplace_back(ref.GetFormID(), pos);
                }
            } else if (const auto base = ref.GetBaseObject()) {
                if (const auto* const found = FindBayRampSpec(doorBase->GetFormID(), doorPos, base->GetFormID(), pos)) {
                    spec = found;
                    rampId = ref.GetFormID();
                    rampPos = pos;
                }
            }
        });
        if (!spec) {
            return std::nullopt;
        }
        BayRamp ramp{ .refFormId = rampId, .spec = *spec };
        for (const auto& [id, pos] : actors) {
            const bool        isOnRamp = IsOnBayRamp(*spec, doorPos, rampPos, pos);
            const auto* const actor = RE::TESForm::LookupByID<RE::Actor>(id);
            if (actor && IsCompanion(*actor) && (isOnRamp || IsInBay(*spec, doorPos, rampPos, pos))) {
                ramp.companions.push_back(id);
            }
            if (isOnRamp) {
                ramp.visitors.push_back({ id, FindWayOffBayRamp(*spec, doorPos, rampPos, pos, ToVec3(player.GetPosition())) });
            }
        }
        return ramp;
    }

    void SetOpenState(RE::TESObjectREFR& ref, bool open, RE::TESObjectREFR* activator)
    {
        // Without a graph this one goes on to doors that have two models, which no ship has.
        if (!HasDoorAnimGraph(&ref)) {
            return;
        }
        using setOpenState_t = void (*)(RE::TESObjectREFR*, RE::TESObjectREFR*, bool);
        static REL::Relocation<setOpenState_t> setOpenState{ REL::ID(IDs::RefSetOpenState) };
        setOpenState(&ref, activator, open);
    }

    void SetRampAtOnce(RE::TESObjectREFR& ramp, bool open)
    {
        // What the game sends to every part of a ship that takes off or lands. Its usual events for doors do nothing here.
        static const RE::BSFixedString kLanded{ "Landed" };
        static const RE::BSFixedString kFlying{ "Flying" };
        ramp.NotifyAnimationGraphImpl(open ? kLanded : kFlying, false);
        if (open) {
            // SetOpenState may have cleared it, and a save has to have the ramp down.
            using setFlag_t = void (*)(RE::TESObjectREFR*, std::uint32_t);
            static REL::Relocation<setFlag_t> setFlag{ REL::ID(IDs::DoorSetOpenStateFlag) };
            setFlag(&ramp, 4u);
        }
    }

    bool IsAirUnsafeAt(RE::TESObjectREFR& outdoorRef)
    {
        return !IsConditionTrue(kBreathableAir, outdoorRef) || IsConditionTrue(kExtremePlanet, outdoorRef) ||
               IsConditionTrue(kHazardousWeather, outdoorRef);
    }

    bool IsInsideAirlock(RE::Actor& actor)
    {
        auto* const keyword = RE::TESForm::LookupByID<RE::BGSKeyword>(kInsideAirlock);
        return keyword && actor.HasKeyword(keyword);
    }

    void SetInsideAirlock(RE::Actor& actor, bool isInside)
    {
        auto* const       quest = RE::TESForm::LookupByID<RE::TESQuest>(kAirlockQuest);
        auto* const       game = RE::GameVM::GetSingleton();
        auto* const       vm = game ? game->GetVM() : nullptr;
        if (!quest || !vm) {
            return;
        }
        const auto& handles = vm->GetObjectHandlePolicy();
        const auto  handle = handles.GetHandleForObject(static_cast<std::uint32_t>(quest->GetFormType()), quest);
        RE::BSTSmartPointer<RE::BSScript::Object> script;
        if (handle == handles.EmptyHandle() ||
            !vm->FindBoundObject(handle, "SQ_Airlock_QuestScript", false, script, true) || !script) {
            REX::WARN("[Airlock] The game's airlock quest has no script, so nobody counts as inside");
            return;
        }
        const bool isSent = vm->DispatchMethodCall(script, "SetActorInside",
            [target = &actor, isInside](RE::BSScrapArray<RE::BSScript::Variable>& args) {
                args.resize(2);
                RE::BSScript::PackVariable(args[0], target);
                RE::BSScript::PackVariable(args[1], isInside);
                return true;
            },
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>(), 0);
        if (!isSent) {
            REX::WARN("[Airlock] The game refused to set 0x{:08X} inside={}", actor.GetFormID(), isInside);
        }
    }

    std::vector<std::uint32_t> FindLeftInsideAirlock(RE::PlayerCharacter& player)
    {
        const auto ship = GetPlayerHomeShipSafe(&player);
        if (!ship) {
            return {};
        }
        const auto isLeftInside = [&](RE::Actor& actor) {
            const auto* const cell = actor.parentCell;
            return cell && IsInsideAirlock(actor) &&
                   (cell->IsInterior() ? GetShipOfCell(cell) == ship : IsBayRampNear(actor, ship.get()));
        };

        std::vector<std::uint32_t> left;
        if (isLeftInside(player)) {
            left.push_back(player.GetFormID());
        }
        if (const auto* const lists = RE::ProcessLists::GetSingleton()) {
            for (const auto& handle : lists->highActorHandles) {
                if (const auto actor = handle.get(); actor && IsCompanion(*actor) && isLeftInside(*actor)) {
                    left.push_back(actor->GetFormID());
                }
            }
        }
        return left;
    }
}
