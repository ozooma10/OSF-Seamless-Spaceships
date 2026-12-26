#pragma once

#include "HatchLid.h"
#include "HatchPolicy.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace OSF::Seamless
{
    // What an open ladder hatch changes about the game's own objects, so that it can all be put back. Every change can be made
    // again without harm, and it returns false when the ref has no 3D or not that part. For the game thread only.
    class HatchChanges
    {
    public:
        // The names have to outlive the change. A collision without one is that of the model's root.
        enum class Until : std::uint8_t
        {
            kLidsShut,    // what would be seen through the hatch
            kWayShut,     // what is in the player's way
            kRoofPassed,  // the hull of the bay
            kOffLadder
        };

        bool HideNode(RE::TESObjectREFR& ref, std::string_view name, Until until);
        bool SuppressCollision(RE::TESObjectREFR& ref, std::string_view name, Until until);
        void HideRef(RE::TESObjectREFR& ref);
        bool MoveHull(RE::TESObjectREFR& hull, const RE::NiPoint3& offset);
        void AddParts(RE::TESObjectREFR& insideHatch, float shaftMeters);

        // Takes the lid out of the hole, or failing that the collision of the whole hatch.
        bool MoveLidAside(RE::TESObjectREFR& hatch, std::string_view collisionName);
        // Has the hatch let only the player through. Their own collision group can change, so repeat this.
        bool KeepLidForOthers(RE::TESObjectREFR& hatch, std::string_view collisionName, const RE::PlayerCharacter& player);
        bool PoseLid(RE::TESObjectREFR& hatch, const HatchParts& parts, const HatchLidPose& pose);

        void Restore(Until until);
        void ShutWay();  // all but what would be seen
        void RestoreAll();

    private:
        enum class Kind : std::uint8_t
        {
            kHiddenNode,
            kNoCollision,
            kHiddenRef,
            kHullMoved,
            kPartsAdded,
            kLidAside,
            kLidForOthers,
            kLidSlid
        };

        struct Change
        {
            std::uint32_t     refFormId{ 0u };
            Kind              kind{};
            Until             until{ Until::kLidsShut };
            std::string_view  name{};
            std::uint32_t     filter{ 0u };      // that the lid had before
            const HatchParts* parts{ nullptr };  // of the lid that has slid
        };

        // Only the first time, so that what comes back is what was there before.
        void Remember(const Change& change);
        [[nodiscard]] bool Has(const RE::TESObjectREFR& ref, Kind kind, std::string_view name) const;
        static void Undo(const Change& change);
        template <class Predicate>
        void RestoreIf(Predicate matches);

        std::vector<Change> m_changes;
    };
}
