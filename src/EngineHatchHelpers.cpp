#include "EngineBindings.h"
#include "EngineSceneWalk.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace OSF::Seamless::Engine
{
    namespace
    {
        [[nodiscard]] HatchPlace ReadHatchPlace(const RE::TESObjectREFR& hatch, const RE::NiPoint3& landing) noexcept
        {
            return { .pos = ToVec3(hatch.GetPosition()), .yaw = hatch.GetAngleZ(), .landing = ToVec3(landing) };
        }

        // Everything in the model with that name, whatever its case.
        template <class Fn>
        void ForEachNamed(RE::TESObjectREFR* ref, std::string_view name, Fn&& visit)
        {
            const auto root = ref ? ref->Get3D(false) : nullptr;
            if (!root) {
                return;
            }
            const RE::BSFixedString wanted{ name };
            WalkSceneGraphBounded(root.get(), [&](RE::NiAVObject& obj, int) {
                if (obj.name == wanted) {
                    visit(obj);
                }
            });
        }

        [[nodiscard]] RE::bhkNPCollisionObject* GetCollision(const RE::NiAVObject& obj) noexcept
        {
            return obj.collisionObject ? obj.collisionObject->GetAsBhkNPCollisionObject() : nullptr;
        }

        // The collision with that name, or that of the root without one.
        template <class Fn>
        void ForEachCollision(RE::TESObjectREFR* ref, std::string_view name, Fn&& visit)
        {
            const auto visitCollision = [&](RE::NiAVObject& obj) {
                if (auto* const collision = GetCollision(obj)) {
                    visit(obj, *collision);
                }
            };
            if (!name.empty()) {
                ForEachNamed(ref, name, visitCollision);
            } else if (const auto root = ref ? ref->Get3D(false) : nullptr) {
                visitCollision(*root);
            }
        }

        struct NodeBody
        {
            RE::NiPointer<RE::NiAVObject> node;
            RE::bhkNPCollisionObject*     collision;
        };

        // Nothing while the body is not in the world.
        [[nodiscard]] std::optional<NodeBody> FindBodyInWorld(RE::TESObjectREFR* ref, std::string_view name)
        {
            constexpr std::uint32_t kNoBodyId = 0x00FFFFFFu;
            using getBodyId_t = std::uint32_t* (*)(RE::bhkNPCollisionObject*, std::uint32_t*);
            static REL::Relocation<getBodyId_t> getBodyId{ REL::ID(IDs::BhkNPGetBodyId) };

            std::optional<NodeBody> found;
            ForEachCollision(ref, name, [&](RE::NiAVObject& obj, RE::bhkNPCollisionObject& collision) {
                std::uint32_t bodyId = kNoBodyId;
                (void)getBodyId(&collision, &bodyId);
                if (!found && (bodyId & kNoBodyId) != kNoBodyId) {
                    found = NodeBody{ .node = RE::NiPointer<RE::NiAVObject>{ &obj }, .collision = &collision };
                }
            });
            return found;
        }

        // Shows a mesh piece where its local transform puts it.
        void ShowPiece(RE::NiAVObject& piece)
        {
            constexpr std::uint64_t kStaysOnParent = 1ull << 45;  // the game ignores the piece's own transform with it
            piece.flags &= ~kStaysOnParent;
            RE::NiUpdateData data{};
            data.flags = data.flags2 = data.flags3 = 0u;
            piece.Update(&data);
        }

        [[nodiscard]] float Reach(const RE::NiPoint3& offset) noexcept
        {
            return std::fabs(offset.x) + std::fabs(offset.y) + std::fabs(offset.z);
        }

        // The mesh pieces of a hatch's lid, each with the model's root and whether it belongs to the latch.
        template <class Fn>
        void ForEachLidPiece(RE::TESObjectREFR* hatch, const HatchParts& parts, Fn&& visit)
        {
            const auto root = hatch ? hatch->Get3D(false) : nullptr;
            if (!root) {
                return;
            }
            const RE::BSFixedString lidName{ parts.lid };
            const RE::BSFixedString latchName{ parts.latch };

            // The walk has left a node once it is no deeper than that.
            constexpr int kOutside = kMaxSceneWalkDepth + 1;
            int           lidDepth = kOutside;
            int           latchDepth = kOutside;
            WalkSceneGraphBounded(root.get(), [&](RE::NiAVObject& obj, int depth) {
                lidDepth = depth <= lidDepth ? kOutside : lidDepth;
                latchDepth = depth <= latchDepth ? kOutside : latchDepth;
                if (obj.GetAsNiNode()) {
                    lidDepth = obj.name == lidName ? depth : lidDepth;
                    latchDepth = !parts.latch.empty() && obj.name == latchName ? depth : latchDepth;
                } else if (lidDepth != kOutside && obj.GetAsBSGeometry()) {
                    visit(*root, obj, latchDepth != kOutside);
                }
            });
        }

        [[nodiscard]] LidPlace PlaceWithin(const RE::NiAVObject& hatch, const RE::NiAVObject& node) noexcept
        {
            const auto axes = node.world.rotate * hatch.world.rotate.Transpose();
            LidPlace   place{ .pos = ToVec3(hatch.world.rotate * (node.world.translate - hatch.world.translate)) };
            for (std::size_t i = 0; i < place.axes.size(); ++i) {
                place.axes[i] = { axes[i].x, axes[i].y, axes[i].z };
            }
            return place;
        }
    }

    std::optional<HatchPair> InspectHatchPair(const DoorInfo& hatch, const RE::TESObjectREFR& ship)
    {
        constexpr float kSamePlaceMeters = 15.0f;
        const auto      other = ResolveLinkedDoor(hatch.linkedDoorHandle);
        DoorInfo        otherInfo{};
        const auto      isPlain = [](const DoorInfo& door) { return !door.isLocked && !door.transitionCell && !door.skipsLoadScreen; };
        if (!hatch.doorRef || !other || other->IsDisabled() || other->IsDeleted() || !other->parentCell || !InspectDoor(other.get(), otherInfo) ||
            !IsLandingHatchPair(hatch.baseFormId, otherInfo.baseFormId) || !isPlain(hatch) || !isPlain(otherInfo) ||
            otherInfo.linkedDoorHandle == 0u) {
            return std::nullopt;
        }

        const bool      startsOutside = hatch.baseFormId == kFormIdOutsideHatch;
        const DoorInfo& outside = startsOutside ? hatch : otherInfo;
        const DoorInfo& inside = startsOutside ? otherInfo : hatch;
        if (!outside.sourceCell || outside.sourceCell->IsInterior() || !inside.sourceCell || inside.sourceCell != outside.destCell) {
            return std::nullopt;
        }

        // Each hatch knows where to put whoever comes through at the other one. Outside, that is usually on the ship.
        auto outsideLanding = inside.destPos;
        if (outsideLanding.GetDistance(outside.doorPos) > kSamePlaceMeters) {
            outsideLanding = ShipPointToWorld(ship, outsideLanding);
        }
        const auto insideLanding = outside.destPos;
        return HatchPair{
            .outside = ReadHatchPlace(*outside.doorRef, outsideLanding),
            .inside = ReadHatchPlace(*inside.doorRef, insideLanding),
            .outsideFormId = outside.doorFormId,
            .insideFormId = inside.doorFormId,
            .outsideHandle = inside.linkedDoorHandle,
            .insideHandle = outside.linkedDoorHandle,
            .outsideCellFormId = outside.sourceCellFormId,
            .insideCellFormId = inside.sourceCellFormId,
            .worldSpaceFormId = outside.sourceCell->cellWorldspace ? outside.sourceCell->cellWorldspace->GetFormID() : 0u,
            .isInsideLandingClear = IsBesideHatch(std::hypot(insideLanding.x - inside.doorPos.x, insideLanding.y - inside.doorPos.y))
        };
    }

    bool SetNodeHidden(RE::TESObjectREFR* ref, std::string_view name, bool hidden)
    {
        bool isFound = false;
        ForEachNamed(ref, name, [&](RE::NiAVObject& obj) {
            obj.SetAppCulled(hidden);
            isFound = true;
        });
        return isFound;
    }

    bool SetNodeCollisionSuppressed(RE::TESObjectREFR* ref, std::string_view name, bool suppressed)
    {
        auto* const world = suppressed ? nullptr : ResolveRefHavokWorld(ref);
        if (!suppressed && !IsValidHavokWorld(world)) {
            return false;
        }
        bool isFound = false;
        ForEachCollision(ref, name, [&](RE::NiAVObject&, RE::bhkNPCollisionObject& collision) {
            if (suppressed) {
                collision.RemoveFromWorld();
            } else {
                collision.AddToWorld(world);
            }
            isFound = true;
        });
        return isFound;
    }

    std::optional<std::uint32_t> GetCollisionFilter(RE::TESObjectREFR* ref, std::string_view name)
    {
        const auto body = FindBodyInWorld(ref, name);
        if (!body) {
            return std::nullopt;
        }
        using getFilter_t = std::uint32_t* (*)(RE::bhkNPCollisionObject*, std::uint32_t*);
        static REL::Relocation<getFilter_t> getFilter{ REL::ID(IDs::BhkNPGetCollisionFilter) };
        std::uint32_t                       filter = 0u;
        (void)getFilter(body->collision, &filter);
        return filter;
    }

    bool SetCollisionFilter(RE::TESObjectREFR* ref, std::string_view name, std::uint32_t filter)
    {
        using setFilter_t = bool (*)(RE::bhkNPCollisionObject*, std::uint32_t);
        static REL::Relocation<setFilter_t> setFilter{ REL::ID(IDs::BhkNPSetCollisionFilter) };
        const auto                          body = FindBodyInWorld(ref, name);
        return body && setFilter(body->collision, filter);
    }

    std::uint32_t GetActorCollisionFilter(const RE::Actor& actor)
    {
        using getFilter_t = std::uint32_t* (*)(const RE::Actor*, std::uint32_t*);
        static REL::Relocation<getFilter_t> getFilter{ REL::ID(IDs::ActorGetCollisionFilter) };
        std::uint32_t                       filter = 0u;
        (void)getFilter(&actor, &filter);
        return filter;
    }

    bool SetHatchLidAside(RE::TESObjectREFR* hatch, std::string_view collisionName, bool aside)
    {
        constexpr float         kToleranceMeters = 0.05f;
        constexpr std::uint64_t kFollowsNode = 0x80u;  // the game puts the body back where the model is with it
        using getTransform_t = bool (*)(RE::bhkNPCollisionObject*, float*);
        using setTransform_t = bool (*)(RE::bhkNPCollisionObject*, const float*);
        static REL::Relocation<getTransform_t> getTransform{ REL::ID(IDs::BhkNPGetTransform) };
        static REL::Relocation<setTransform_t> setTransform{ REL::ID(IDs::BhkNPSetTransform) };

        const auto                found = FindBodyInWorld(hatch, collisionName);
        alignas(16) BodyTransform body{};
        if (!found || !getTransform(found->collision, body.data())) {
            return false;
        }

        // The model never moves, so the distance from it tells which way round the body is now.
        const auto& model = found->node->world.translate;
        const float moved = std::hypot(body[12] - model.x, body[13] - model.y);
        const bool  isAside = moved > kHatchToLadderMeters;
        if (std::fabs(moved - (isAside ? 2.0f * kHatchToLadderMeters : 0.0f)) > kToleranceMeters) {
            return false;
        }

        if (aside) {
            found->collision->unk18 &= ~kFollowsNode;
        } else {
            found->collision->unk18 |= kFollowsNode;
        }
        if (aside != isAside) {
            body = TurnHalfAroundLadder(body);
        }
        return setTransform(found->collision, body.data());
    }

    bool IsHatchLidAtRest(RE::TESObjectREFR* hatch, const HatchParts& parts)
    {
        constexpr float kTolerance = 1.0e-4f;
        bool            isFound = false;
        bool            isAtRest = true;
        ForEachLidPiece(hatch, parts, [&](const RE::NiAVObject&, const RE::NiAVObject& piece, bool isLatch) {
            const auto& rotate = piece.local.rotate;
            isFound = isFound || !isLatch;
            isAtRest = isAtRest && Reach(piece.local.translate) < kTolerance &&
                       rotate[0].x + rotate[1].y + rotate[2].z > 3.0f - kTolerance;
        });
        return isFound && isAtRest;
    }

    bool SetHatchLidPose(RE::TESObjectREFR* hatch, const HatchParts& parts, const HatchLidPose& pose)
    {
        bool isFound = false;
        ForEachLidPiece(hatch, parts, [&](const RE::NiAVObject& root, RE::NiAVObject& piece, bool isLatch) {
            const auto node = parts.hasClip && piece.parent ? PlaceWithin(root, *piece.parent) : LidPlace{};
            const auto [axes, pos] = PlaceLidPiece(node, pose, parts.hinge, isLatch);
            for (std::size_t i = 0; i < axes.size(); ++i) {
                piece.local.rotate[i] = { axes[i].x, axes[i].y, axes[i].z, 0.0f };
            }
            piece.local.translate = ToNiPoint3(pos);
            ShowPiece(piece);
            isFound = true;
        });
        return isFound;
    }

    bool SetHullOffset(RE::TESObjectREFR* hull, const RE::NiPoint3& offset)
    {
        // Nearly every piece lies on its parent, so its place tells how far it was moved, also after the game has loaded the
        // model anew. The few that lie elsewhere stay there.
        constexpr float kFarthestMeters = 0.02f;
        const auto      root = hull ? hull->Get3D(false) : nullptr;
        bool            isFound = false;
        WalkSceneGraphBounded(root.get(), [&](RE::NiAVObject& obj, int) {
            if (obj.parent && obj.GetAsBSGeometry() && Reach(obj.local.translate) <= kFarthestMeters) {
                obj.local.translate = obj.parent->world.rotate * offset;
                ShowPiece(obj);
                isFound = true;
            }
        });
        return isFound;
    }
}
