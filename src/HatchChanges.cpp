#include "HatchChanges.h"

#include "EngineBindings.h"

#include <algorithm>
#include <functional>
#include <ranges>

namespace OSF::Seamless
{
    bool HatchChanges::HideNode(RE::TESObjectREFR& ref, std::string_view name, Until until)
    {
        if (!Engine::SetNodeHidden(&ref, name, true)) {
            return false;
        }
        Remember({ .refFormId = ref.GetFormID(), .kind = Kind::kHiddenNode, .until = until, .name = name });
        return true;
    }

    bool HatchChanges::SuppressCollision(RE::TESObjectREFR& ref, std::string_view name, Until until)
    {
        if (Has(ref, Kind::kNoCollision, name)) {
            return true;
        }
        if (!Engine::SetNodeCollisionSuppressed(&ref, name, true)) {
            return false;
        }
        Remember({ .refFormId = ref.GetFormID(), .kind = Kind::kNoCollision, .until = until, .name = name });
        return true;
    }

    void HatchChanges::HideRef(RE::TESObjectREFR& ref)
    {
        if (Engine::SetRefVisualHidden(&ref, true)) {
            (void)Engine::SetRefCollisionSuppressed(&ref, true);
            Remember({ .refFormId = ref.GetFormID(), .kind = Kind::kHiddenRef });
        }
    }

    bool HatchChanges::MoveHull(RE::TESObjectREFR& hull, const RE::NiPoint3& offset)
    {
        if (!Engine::SetHullOffset(&hull, offset)) {
            return false;
        }
        Remember({ .refFormId = hull.GetFormID(), .kind = Kind::kHullMoved });
        return true;
    }

    void HatchChanges::AddParts(RE::TESObjectREFR& insideHatch, float shaftMeters)
    {
        if (!Engine::AddHatchParts(&insideHatch, shaftMeters) && !Has(insideHatch, Kind::kPartsAdded, {})) {
            REX::WARN("[Ladder] A model for hatch 0x{:08X} is missing, so part of its ladder or shaft is as well", insideHatch.GetFormID());
        }
        Remember({ .refFormId = insideHatch.GetFormID(), .kind = Kind::kPartsAdded });
    }

    bool HatchChanges::MoveLidAside(RE::TESObjectREFR& hatch, std::string_view collisionName)
    {
        if (!Engine::SetHatchLidAside(&hatch, collisionName, true)) {
            // A way through matters more than a solid ladder.
            REX::WARN("[Ladder] The lid of hatch 0x{:08X} would not move aside, so nothing of the hatch is solid while it is open", hatch.GetFormID());
            return SuppressCollision(hatch, collisionName, Until::kWayShut);
        }
        Remember({ .refFormId = hatch.GetFormID(), .kind = Kind::kLidAside, .until = Until::kWayShut, .name = collisionName });
        return true;
    }

    bool HatchChanges::KeepLidForOthers(RE::TESObjectREFR& hatch, std::string_view collisionName, const RE::PlayerCharacter& player)
    {
        const auto wanted = FilterStoppingOthers(Engine::GetActorCollisionFilter(player));
        const auto current = Engine::GetCollisionFilter(&hatch, collisionName);
        if (!wanted || !current || (*current != *wanted && !Engine::SetCollisionFilter(&hatch, collisionName, *wanted))) {
            return false;
        }
        if (*current != *wanted) {
            Remember({ .refFormId = hatch.GetFormID(), .kind = Kind::kLidForOthers, .until = Until::kWayShut, .name = collisionName, .filter = *current });
        }
        return true;
    }

    bool HatchChanges::PoseLid(RE::TESObjectREFR& hatch, const HatchParts& parts, const HatchLidPose& pose)
    {
        if (!Engine::SetHatchLidPose(&hatch, parts, pose)) {
            return false;
        }
        Remember({ .refFormId = hatch.GetFormID(), .kind = Kind::kLidSlid, .parts = &parts });
        return true;
    }

    void HatchChanges::Restore(Until until)
    {
        RestoreIf([until](const Change& change) { return change.until == until; });
    }

    void HatchChanges::ShutWay()
    {
        RestoreIf([](const Change& change) { return change.until != Until::kLidsShut; });
    }

    void HatchChanges::RestoreAll()
    {
        RestoreIf([](const Change&) { return true; });
    }

    void HatchChanges::Remember(const Change& change)
    {
        const bool isKnown = std::ranges::any_of(m_changes, [&](const Change& known) {
            return known.refFormId == change.refFormId && known.kind == change.kind && known.name == change.name;
        });
        if (!isKnown) {
            m_changes.push_back(change);
        }
    }

    bool HatchChanges::Has(const RE::TESObjectREFR& ref, Kind kind, std::string_view name) const
    {
        return std::ranges::any_of(m_changes, [&](const Change& change) {
            return change.refFormId == ref.GetFormID() && change.kind == kind && change.name == name;
        });
    }

    // Where the game has unloaded the ref in the meantime there is nothing to undo, so failing is fine.
    void HatchChanges::Undo(const Change& change)
    {
        auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(change.refFormId);
        if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
            return;
        }
        switch (change.kind) {
        case Kind::kHiddenNode:
            (void)Engine::SetNodeHidden(ref, change.name, false);
            break;
        case Kind::kNoCollision:
            (void)Engine::SetNodeCollisionSuppressed(ref, change.name, false);
            break;
        case Kind::kHiddenRef:
            (void)Engine::SetRefVisualHidden(ref, false);
            (void)Engine::SetRefCollisionSuppressed(ref, false);
            break;
        case Kind::kHullMoved:
            (void)Engine::SetHullOffset(ref, {});
            break;
        case Kind::kPartsAdded:
            Engine::RemoveHatchParts(ref);
            break;
        case Kind::kLidAside:
            (void)Engine::SetHatchLidAside(ref, change.name, false);
            break;
        case Kind::kLidForOthers:
            (void)Engine::SetCollisionFilter(ref, change.name, change.filter);
            break;
        case Kind::kLidSlid:
            (void)Engine::SetHatchLidPose(ref, *change.parts, {});
            break;
        }
    }

    template <class Predicate>
    void HatchChanges::RestoreIf(Predicate matches)
    {
        const auto first = std::ranges::stable_partition(m_changes, std::not_fn(matches)).begin();
        const std::vector<Change> undone(first, m_changes.end());
        m_changes.erase(first, m_changes.end());

        // Newest first, so a hatch is back in its world before its lid is.
        for (const auto& change : undone | std::views::reverse) {
            Undo(change);
        }
    }
}
