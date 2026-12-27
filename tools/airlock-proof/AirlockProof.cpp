#include "AirlockProof.h"

#include "DoorwayMath.h"
#include "EngineBindings.h"
#include "EngineSceneWalk.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <numbers>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace OSF::Seamless::AirlockProof
{
    namespace
    {
        namespace IDs = Engine::IDs;

        constexpr std::uint32_t kNoBodyId = 0x00FFFFFF;
        constexpr float         kDegrees = 180.0f / std::numbers::pi_v<float>;
        constexpr std::uint32_t kViewBlocker = 0x00217134;  // LoadDoor_ViewBlocker01
        constexpr std::array    kDockingDoors{ 0x00169FABu, 0x0005E82Fu, 0x00001B9Eu, 0x0003E236u };

        using Args = std::span<const std::string>;

        // Where the door stands, without its height above the floor. The game turns clockwise seen from above.
        struct DoorSpace
        {
            RE::NiPoint3 origin{};
            RE::NiPoint3 out{};
            RE::NiPoint3 along{};
            float        yaw{ 0.0f };

            [[nodiscard]] RE::NiPoint3 ToWorld(const RE::NiPoint3& at) const
            {
                return { origin.x + out.x * at.x + along.x * at.y, origin.y + out.y * at.x + along.y * at.y, origin.z + at.z };
            }

            [[nodiscard]] RE::NiPoint3 FromWorld(const RE::NiPoint3& at) const
            {
                const RE::NiPoint3 d{ at.x - origin.x, at.y - origin.y, at.z - origin.z };
                return { d.x * out.x + d.y * out.y, d.x * along.x + d.y * along.y, d.z };
            }

            // The heading that looks along +x.
            [[nodiscard]] float OutHeading() const { return std::atan2(out.x, out.y); }
        };

        [[nodiscard]] DoorSpace GetDoorSpace(const RE::TESObjectREFR& door)
        {
            const auto  pos = door.GetPosition();
            const float yaw = door.GetAngle().z;
            return {
                .origin = { pos.x, pos.y, pos.z },
                .out = { std::cos(yaw), -std::sin(yaw), 0.0f },
                .along = { std::sin(yaw), std::cos(yaw), 0.0f },
                .yaw = yaw
            };
        }

        struct Piece
        {
            RE::NiPointer<RE::BSFadeNode> node;
        };

        struct Passed
        {
            std::uint32_t                                    refId{ 0u };
            std::vector<RE::NiPointer<RE::NiAVObject>>       hidden;
            std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, std::uint32_t>> bodies;  // with their own filter
        };

        struct Walk
        {
            DoorSpace door{};
            float     toX{ 0.0f };
            bool      isForward{ true };
            bool      isPush{ false };
            bool      isGlide{ false };
            float     glideX{ 0.0f };
            double    lastFrameMs{ 0.0 };
            double    startMs{ 0.0 };
            double    lastLogMs{ 0.0 };
        };

        std::vector<Piece>  g_pieces;
        std::vector<Passed> g_passed;
        std::optional<Walk> g_walk;

        [[nodiscard]] std::optional<float> ParseFloat(std::string_view text)
        {
            float value = 0.0f;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
            return error == std::errc{} && end == text.data() + text.size() ? std::optional{ value } : std::nullopt;
        }

        template <class T>
        [[nodiscard]] T* ParseForm(std::string_view text)
        {
            std::uint32_t id = 0u;
            const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
            return error == std::errc{} && end == text.data() + text.size() ? RE::TESForm::LookupByID<T>(id) : nullptr;
        }

        [[nodiscard]] std::uint32_t GetBaseId(const RE::TESObjectREFR& ref)
        {
            const auto base = ref.GetBaseObject();
            return base ? base->GetFormID() : 0u;
        }

        // ---- Collision ------------------------------------------------------------------------------------------------------

        using Collision = RE::bhkNPCollisionObject;

        [[nodiscard]] Collision* GetCollision(RE::NiAVObject& object)
        {
            return object.collisionObject ? object.collisionObject->GetAsBhkNPCollisionObject() : nullptr;
        }

        [[nodiscard]] std::uint32_t GetBodyId(Collision* collision)
        {
            using getBodyId_t = std::uint32_t* (*)(Collision*, std::uint32_t*);
            static REL::Relocation<getBodyId_t> getBodyId{ REL::ID(IDs::BhkNPGetBodyId) };
            std::uint32_t                       id = kNoBodyId;
            (void)getBodyId(collision, &id);
            return id & kNoBodyId;
        }

        [[nodiscard]] bool IsInWorld(Collision* collision) { return GetBodyId(collision) != kNoBodyId; }

        [[nodiscard]] std::uint32_t GetFilter(Collision* collision)
        {
            using getFilter_t = std::uint32_t* (*)(Collision*, std::uint32_t*);
            static REL::Relocation<getFilter_t> getFilter{ REL::ID(IDs::BhkNPGetCollisionFilter) };
            std::uint32_t                       filter = 0u;
            (void)getFilter(collision, &filter);
            return filter;
        }

        bool SetFilter(Collision* collision, std::uint32_t filter)
        {
            using setFilter_t = bool (*)(Collision*, std::uint32_t);
            static REL::Relocation<setFilter_t> setFilter{ REL::ID(IDs::BhkNPSetCollisionFilter) };
            return setFilter(collision, filter);
        }

        [[nodiscard]] std::optional<RE::NiPoint3> GetBodyPlace(Collision* collision)
        {
            using getTransform_t = bool (*)(Collision*, float*);
            static REL::Relocation<getTransform_t> getTransform{ REL::ID(IDs::BhkNPGetTransform) };
            alignas(16) std::array<float, 16>      body{};
            return getTransform(collision, body.data()) ? std::optional{ RE::NiPoint3{ body[12], body[13], body[14] } } : std::nullopt;
        }

        template <class Fn>
        void ForEachCollision(RE::NiAVObject* root, Fn&& visit)
        {
            Engine::WalkSceneGraphBounded(root, [&](RE::NiAVObject& object, int) {
                if (auto* const collision = GetCollision(object)) {
                    visit(object, collision);
                }
            });
        }

        // The game's own ray for placing feet. It meets walls, floors and fixed furniture, and nothing of the player's group.
        [[nodiscard]] std::optional<RE::NiPoint3> FindSolidBetween(RE::PlayerCharacter& player, RE::bhkWorld* world, const RE::NiPoint3& from, const RE::NiPoint3& to)
        {
            using castFootIKRay_t = bool (*)(RE::Actor*, RE::bhkWorld*, const float*, const float*, float*, float*, bool, bool*);
            static REL::Relocation<castFootIKRay_t> castFootIKRay{ REL::ID(104441) };  // RVA 0x1B03FF0
            alignas(16) const float                 start[4]{ from.x, from.y, from.z, 0.0f };
            alignas(16) const float                 end[4]{ to.x, to.y, to.z, 0.0f };
            alignas(16) float                       hit[4]{};
            alignas(16) float                       normal[4]{};
            bool                                    hitFirst = false;
            if (!castFootIKRay(&player, world, start, end, hit, normal, false, &hitFirst)) {
                return std::nullopt;
            }
            return RE::NiPoint3{ hit[0], hit[1], hit[2] };
        }

        // ---- Pieces ---------------------------------------------------------------------------------------------------------

        // Both as in EngineHatchParts.cpp.
        [[nodiscard]] RE::NiPointer<RE::BSFadeNode> NewFadeNode()
        {
            using allocate_t = void* (*)(std::size_t);
            using construct_t = RE::BSFadeNode* (*)(void*);
            static REL::Relocation<allocate_t>  allocate{ REL::ID(IDs::EngineAllocate) };
            static REL::Relocation<construct_t> construct{ REL::ID(IDs::BSFadeNodeConstruct) };
            auto* const                         memory = allocate(sizeof(RE::BSFadeNode));
            return RE::NiPointer<RE::BSFadeNode>{ memory ? construct(memory) : nullptr };
        }

        [[nodiscard]] RE::NiPointer<RE::NiAVObject> LoadModel(const char* path)
        {
            struct Params
            {
                std::uint32_t flags{ 0x12000001u };
                std::byte     unk04[12]{};
            };
            struct Entry
            {
                virtual ~Entry() = default;
                virtual void Release() = 0;

                std::byte       unk08[0x18];
                RE::NiAVObject* model;  // 20
            };
            static_assert(offsetof(Entry, model) == 0x20);
            using demand_t = std::int32_t (*)(const char*, Entry**, const Params&);
            using clone_t = RE::NiObject* (*)(RE::NiObject*);
            static REL::Relocation<demand_t> demand{ REL::ID(IDs::ModelDBDemand) };
            static REL::Relocation<clone_t>  clone{ REL::ID(IDs::NiObjectClone) };

            Entry* entry = nullptr;
            if (demand(path, &entry, Params{}) != 0 || !entry) {
                return {};
            }
            RE::NiPointer<RE::NiAVObject> copy{ entry->model ? static_cast<RE::NiAVObject*>(clone(entry->model)) : nullptr };
            entry->Release();
            return copy;
        }

        // The rows of a rotation are the turned thing's own axes.
        [[nodiscard]] RE::NiMatrix3 MakeAxes(const DoorSpace& door, float yaw)
        {
            const float c = std::cos(yaw);
            const float s = std::sin(yaw);
            const auto  mix = [&](float a, float b) {
                return RE::NiPoint4{ door.out.x * a + door.along.x * b, door.out.y * a + door.along.y * b, 0.0f, 0.0f };
            };
            return { mix(c, s), mix(-s, c), RE::NiPoint4{ 0.0f, 0.0f, 1.0f, 0.0f } };
        }

        [[nodiscard]] std::string AddPiece(RE::TESObjectREFR& ref, const RE::NiPoint3& at, float yawDegrees, const std::string& path)
        {
            const auto  root = ref.Get3D(false);
            auto* const parent = root ? root->GetAsNiNode() : nullptr;
            auto* const world = Engine::ResolveRefHavokWorld(&ref);
            if (!parent || !Engine::IsValidHavokWorld(world)) {
                return "piece: the door is not loaded\n";
            }
            const auto model = LoadModel(path.c_str());
            const auto fade = NewFadeNode();
            if (!model || !fade) {
                return std::format("piece: could not load {}\n", path);
            }
            const auto door = GetDoorSpace(ref);
            const auto place = door.ToWorld(at);
            const auto axes = MakeAxes(door, yawDegrees / kDegrees);
            fade->name = "OSFAirlockProof";
            fade->local.MakeIdentity();
            fade->local.rotate = axes * parent->world.rotate.Transpose();
            fade->local.translate = parent->world.rotate * (place - parent->world.translate);
            fade->AttachChild(model.get(), true);
            parent->AttachChild(fade.get(), true);
            RE::NiUpdateData data{};
            data.flags = data.flags2 = data.flags3 = 0u;
            fade->Update(&data);

            const auto& modelAt = model->world.translate;
            auto        reply = std::format("piece {} at=({:.2f},{:.2f},{:.2f}) wanted=({:.2f},{:.2f},{:.2f})\n", path,
                modelAt.x, modelAt.y, modelAt.z, place.x, place.y, place.z);
            int bodies = 0;
            ForEachCollision(fade.get(), [&](RE::NiAVObject& object, Collision* collision) {
                const bool wasInWorld = IsInWorld(collision);
                if (!wasInWorld) {
                    collision->AddToWorld(world);
                }
                if (!IsInWorld(collision)) {
                    reply += std::format("  body of '{}' NOT in the world\n", object.name.c_str());
                    return;
                }
                ++bodies;
                const auto bodyAt = GetBodyPlace(collision).value_or(RE::NiPoint3{});
                reply += std::format("  body of '{}' id={:06X} wasInWorld={} filter={:08X} body=({:.2f},{:.2f},{:.2f}) node=({:.2f},{:.2f},{:.2f})\n",
                    object.name.c_str(), GetBodyId(collision), wasInWorld, GetFilter(collision), bodyAt.x, bodyAt.y, bodyAt.z,
                    object.world.translate.x, object.world.translate.y, object.world.translate.z);
            });
            g_pieces.push_back({ fade });
            return reply + std::format("piece added bodies={}\n", bodies);
        }

        // ---- What is in the way ---------------------------------------------------------------------------------------------

        // Engine::SetRefPartsHidden stops at 64 parts, and the large docking door has 86. The root stays as it is, because what
        // is added to the door hangs below it too.
        [[nodiscard]] std::vector<RE::NiPointer<RE::NiAVObject>> HideParts(RE::NiAVObject& root)
        {
            constexpr std::uint64_t                    kAppCulled = 1;
            std::vector<RE::NiPointer<RE::NiAVObject>> hidden;
            if (const auto* const node = root.GetAsNiNode(); node && node->children) {
                for (std::uint16_t i = 0u; i < node->childrenSize; ++i) {
                    if (auto* const part = node->children[i]; part && (part->flags & kAppCulled) == 0) {
                        part->SetAppCulled(true);
                        hidden.emplace_back(part);
                    }
                }
            }
            return hidden;
        }

        [[nodiscard]] std::string LetPass(RE::TESObjectREFR& ref)
        {
            const auto  root = ref.Get3D(false);
            auto* const player = RE::PlayerCharacter::GetSingleton();
            if (!root) {
                return "pass: not loaded\n";
            }
            const auto  playerFilter = Engine::GetActorCollisionFilter(*player);
            Passed      passed{ .refId = ref.GetFormID(), .hidden = HideParts(*root) };
            std::string reply;
            ForEachCollision(root.get(), [&](RE::NiAVObject& object, Collision* collision) {
                if (!IsInWorld(collision)) {
                    return;
                }
                const auto own = GetFilter(collision);
                // Two bodies of one group never meet, so this stops everything but the player.
                const auto shared = (own & 0x0000FFFFu) | (playerFilter & 0xFFFF0000u);
                const bool isSet = SetFilter(collision, shared);
                passed.bodies.emplace_back(&object, own);
                reply += std::format("  body of '{}' id={:06X} filter={:08X}->{:08X} set={}\n", object.name.c_str(), GetBodyId(collision), own, shared, isSet);
            });
            reply += std::format("pass {:08X} hidden={} bodies={} player={:08X}\n", passed.refId, passed.hidden.size(), passed.bodies.size(), playerFilter);
            g_passed.push_back(std::move(passed));
            return reply;
        }

        [[nodiscard]] std::string CastAcross(RE::TESObjectREFR& ref, float fromX, float toX)
        {
            auto* const player = RE::PlayerCharacter::GetSingleton();
            auto* const world = Engine::ResolveRefHavokWorld(&ref);
            const auto  door = GetDoorSpace(ref);
            auto        reply = std::format("rays {:08X} from x={:.2f} to x={:.2f}, where each one stops\n        ", ref.GetFormID(), fromX, toX);
            for (float y = -1.4f; y < 1.41f; y += 0.2f) {
                reply += std::format("{:6.1f}", y);
            }
            for (float z = 2.6f; z > 0.0f; z -= 0.2f) {
                reply += std::format("\n  z={:4.1f}", z);
                for (float y = -1.4f; y < 1.41f; y += 0.2f) {
                    const auto hit = FindSolidBetween(*player, world, door.ToWorld({ fromX, y, z }), door.ToWorld({ toX, y, z }));
                    reply += hit ? std::format("{:6.2f}", door.FromWorld(*hit).x) : std::string{ "     ." };
                }
            }
            return reply + "\n";
        }

        [[nodiscard]] std::string MeasureFloor(RE::TESObjectREFR& ref, float fromX, float toX)
        {
            auto* const player = RE::PlayerCharacter::GetSingleton();
            auto* const world = Engine::ResolveRefHavokWorld(&ref);
            const auto  door = GetDoorSpace(ref);
            auto        reply = std::format("floor {:08X}, its height above the door's\n        ", ref.GetFormID());
            for (float y = -1.0f; y < 1.01f; y += 0.25f) {
                reply += std::format("{:7.2f}", y);
            }
            for (float x = fromX; x < toX + 0.01f; x += 0.2f) {
                reply += std::format("\n  x={:4.1f}", x);
                for (float y = -1.0f; y < 1.01f; y += 0.25f) {
                    const auto hit = FindSolidBetween(*player, world, door.ToWorld({ x, y, 1.2f }), door.ToWorld({ x, y, -3.0f }));
                    reply += hit ? std::format("{:7.2f}", door.FromWorld(*hit).z) : std::string{ "      ." };
                }
            }
            return reply + "\n";
        }

        [[nodiscard]] std::string ListRefs(const RE::TESObjectCELL& cell)
        {
            std::string reply;
            cell.ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                const auto base = ref ? GetBaseId(*ref) : 0u;
                if (base == kViewBlocker || std::ranges::contains(kDockingDoors, base)) {
                    const auto pos = ref->GetPosition();
                    reply += std::format("ref={:08X} base={:08X} loaded={} disabled={} pos=({:.2f},{:.2f},{:.2f}) yaw={:.1f}\n", ref->GetFormID(), base,
                        ref->Get3D(false) != nullptr, ref->IsDisabled(), pos.x, pos.y, pos.z, ref->GetAngle().z * kDegrees);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
            return reply + std::format("list cell={:08X}\n", cell.GetFormID());
        }

        // Everything drawn together with the object. Much of a cell has no 3D that its refs know of.
        template <class Fn>
        std::size_t ForEachInScene(RE::NiAVObject& object, Fn&& visit)
        {
            constexpr std::size_t kMostObjects = 400000;
            RE::NiAVObject*       top = &object;
            while (top->parent) {
                top = top->parent;
            }
            std::vector<RE::NiAVObject*> open{ top };
            std::size_t                  seen = 0;
            while (!open.empty() && seen < kMostObjects) {
                auto* const next = open.back();
                open.pop_back();
                ++seen;
                visit(*next);
                if (const auto* const node = next->GetAsNiNode(); node && node->children) {
                    for (std::uint16_t i = 0u; i < node->childrenSize; ++i) {
                        if (auto* const child = node->children[i]) {
                            open.push_back(child);
                        }
                    }
                }
            }
            return seen;
        }

        [[nodiscard]] std::string DescribePath(const RE::NiAVObject& object)
        {
            std::string path;
            for (const RE::NiAVObject* up = &object; up; up = up->parent) {
                path += std::format(" '{}'", up->name.c_str());
            }
            return path;
        }

        [[nodiscard]] std::string HideNamed(RE::TESObjectREFR& ref, std::string_view name)
        {
            const auto root = ref.Get3D(false);
            if (!root) {
                return "hide: not loaded\n";
            }
            std::string reply;
            Passed      passed{ .refId = ref.GetFormID() };
            const auto  seen = ForEachInScene(*root, [&](RE::NiAVObject& object) {
                if (std::string_view{ object.name.c_str() }.starts_with(name)) {
                    object.SetAppCulled(true);
                    passed.hidden.emplace_back(&object);
                    reply += "  hidden:" + DescribePath(object) + "\n";
                }
            });
            const auto  hidden = passed.hidden.size();
            g_passed.push_back(std::move(passed));
            return reply + std::format("hide '{}' hidden={} of objects={}\n", name, hidden, seen);
        }

        // Lists the models drawn around the doorway, whichever cell or ship they belong to.
        [[nodiscard]] std::string ListDrawn(RE::TESObjectREFR& ref, float meters)
        {
            const auto root = ref.Get3D(false);
            if (!root) {
                return "drawn: not loaded\n";
            }
            const auto  door = GetDoorSpace(ref);
            const auto  middle = door.ToWorld({ 0.0f, 0.0f, 1.2f });
            std::string reply;
            const auto  seen = ForEachInScene(*root, [&](RE::NiAVObject& object) {
                const auto& bound = object.worldBound;
                if (object.GetAsNiNode() && bound.radius > 0.5f && bound.center.GetDistance(middle) <= meters) {
                    const auto at = door.FromWorld(bound.center);
                    reply += std::format("  center=({:.2f},{:.2f},{:.2f}) radius={:.2f}:{}\n", at.x, at.y, at.z, bound.radius, DescribePath(object));
                }
            });
            return reply + std::format("drawn within {:.2f} m of the middle of the doorway, objects={}\n", meters, seen);
        }

        // The ship that an engine or other part outside belongs to. Null for anything else.
        [[nodiscard]] RE::TESObjectREFR* GetShipOfOutsidePart(const RE::TESObjectREFR& part)
        {
            if (!part.extraDataList) {
                return nullptr;
            }
            using fn_t = RE::TESObjectREFR* (*)(const RE::TESObjectREFR*);
            static REL::Relocation<fn_t> fn{ REL::ID(57351) };  // Spaceship_GetExteriorRefOwner, RVA 0x92F200
            return fn(&part);
        }

        // Hides the parts of the ship's outer hull with that in their names. The game draws the hull from inside the ship too.
        [[nodiscard]] std::string HideHull(RE::TESObjectREFR& inside, std::string_view name)
        {
            const auto ship = Engine::GetShipOfCell(inside.parentCell);
            if (!ship || !ship->parentCell) {
                return "hull: not aboard a ship\n";
            }
            std::string reply;
            std::size_t parts = 0;
            for (const auto* const cell : Engine::CollectLandedShipCells(ship.get(), ship->parentCell->cellWorldspace)) {
                cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& part) {
                    const auto root = part && GetShipOfOutsidePart(*part) == ship.get() ? part->Get3D(false) : nullptr;
                    if (root) {
                        const std::string_view model = root->name.c_str();
                        if (model.contains(name)) {
                            Passed passed{ .refId = part->GetFormID(), .hidden = HideParts(*root) };
                            reply += std::format("  {:08X} base={:08X} '{}' hidden={}\n", part->GetFormID(), GetBaseId(*part), model, passed.hidden.size());
                            g_passed.push_back(std::move(passed));
                            ++parts;
                        }
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }
            return reply + std::format("hull of {:08X} parts hidden={}\n", ship->GetFormID(), parts);
        }

        [[nodiscard]] std::string ListNear(RE::TESObjectREFR& ref, float meters)
        {
            const auto        door = GetDoorSpace(ref);
            const auto        middle = door.ToWorld({ 0.0f, 0.0f, 1.2f });
            const auto* const cell = ref.parentCell;
            std::string       reply;
            if (!cell) {
                return "near: no cell\n";
            }
            cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& other) {
                const auto root = other ? other->Get3D(false) : nullptr;
                if (root) {
                    const auto& bound = root->worldBound;
                    const auto  at = door.FromWorld(bound.center);
                    if (bound.center.GetDistance(middle) <= bound.radius + meters) {
                        reply += std::format("  {:08X} base={:08X} '{}' center=({:.2f},{:.2f},{:.2f}) radius={:.2f}\n", other->GetFormID(), GetBaseId(*other), root->name.c_str(), at.x, at.y, at.z, bound.radius);
                    }
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
            return reply + std::format("near {:08X} within {:.2f} m of the middle of the doorway\n", ref.GetFormID(), meters);
        }

        // ---- Walking --------------------------------------------------------------------------------------------------------

        void StopWalk(const char* why, const RE::NiPoint3& at, double ms)
        {
            Engine::SetPlayerAutoMove(false);
            REX::INFO("[Airlock] WALK_END why={} ms={:.0f} at=({:.2f},{:.2f},{:.2f})", why, ms, at.x, at.y, at.z);
            g_walk.reset();
        }

        [[nodiscard]] std::string StartWalk(RE::TESObjectREFR& ref, float toX, bool isPush)
        {
            const auto* const player = RE::PlayerCharacter::GetSingleton();
            const auto        door = GetDoorSpace(ref);
            const auto        pos = player->GetPosition();
            const auto        at = door.FromWorld({ pos.x, pos.y, pos.z });
            g_walk = Walk{ .door = door, .toX = toX, .isForward = toX > at.x, .isPush = isPush };
            REX::INFO("[Airlock] WALK_START mode={} from=({:.2f},{:.2f},{:.2f}) toX={:.2f}", isPush ? "push" : "auto", at.x, at.y, at.z, toX);
            return "walk: started\n";
        }

        // Puts the player a little further along every frame, whatever is in the way, as on a ladder.
        [[nodiscard]] std::string StartGlide(RE::TESObjectREFR& ref, float toX)
        {
            (void)StartWalk(ref, toX, false);
            const auto pos = RE::PlayerCharacter::GetSingleton()->GetPosition();
            g_walk->isGlide = true;
            g_walk->glideX = g_walk->door.FromWorld({ pos.x, pos.y, pos.z }).x;
            return "glide: started\n";
        }

        [[nodiscard]] std::string Clear()
        {
            Engine::SetPlayerAutoMove(false);
            g_walk.reset();
            for (const auto& piece : g_pieces) {
                ForEachCollision(piece.node.get(), [](RE::NiAVObject&, Collision* collision) {
                    if (IsInWorld(collision)) {
                        collision->RemoveFromWorld();
                    }
                });
                if (piece.node->parent) {
                    piece.node->parent->DetachChildNoOut(piece.node.get());
                }
            }
            for (const auto& passed : g_passed) {
                for (const auto& [object, filter] : passed.bodies) {
                    if (auto* const collision = GetCollision(*object); collision && IsInWorld(collision)) {
                        SetFilter(collision, filter);
                    }
                }
                for (const auto& part : passed.hidden) {
                    part->SetAppCulled(false);
                }
            }
            const auto reply = std::format("clear pieces={} passed={}\n", g_pieces.size(), g_passed.size());
            g_pieces.clear();
            g_passed.clear();
            return reply;
        }

        // ---- Commands -------------------------------------------------------------------------------------------------------

        [[nodiscard]] std::string Execute(Args args)
        {
            const std::string usage = "list | near | at | piece | pass | rays | floor | walk | glide | drawn | hide | hull | clear\n";
            if (args.empty() || !RE::PlayerCharacter::GetSingleton()) {
                return usage;
            }
            const auto& verb = args[0];
            if (verb == "clear") {
                return Clear();
            }
            if (verb == "list" && args.size() == 2) {
                const auto* const cell = ParseForm<RE::TESObjectCELL>(args[1]);
                return cell ? ListRefs(*cell) : "list: no such cell\n";
            }
            auto* const ref = args.size() > 1 ? ParseForm<RE::TESObjectREFR>(args[1]) : nullptr;
            if (!ref) {
                return "no such ref\n";
            }
            const auto number = [&](std::size_t i) { return i < args.size() ? ParseFloat(args[i]).value_or(0.0f) : 0.0f; };
            if (verb == "pass") {
                return LetPass(*ref);
            }
            if (verb == "at" && args.size() == 5) {
                const auto door = GetDoorSpace(*ref);
                const auto at = door.ToWorld({ number(2), number(3), number(4) });
                return std::format("place=({:.3f},{:.3f},{:.3f}) heading={:.2f}\n", at.x, at.y, at.z, door.OutHeading() * kDegrees);
            }
            if (verb == "piece" && args.size() == 7) {
                return AddPiece(*ref, { number(2), number(3), number(4) }, number(5), args[6]);
            }
            if (verb == "near" && args.size() == 3) {
                return ListNear(*ref, number(2));
            }
            if (verb == "hide" && args.size() == 3) {
                return HideNamed(*ref, args[2]);
            }
            if (verb == "hull" && args.size() == 3) {
                return HideHull(*ref, args[2]);
            }
            if (verb == "drawn" && args.size() == 3) {
                return ListDrawn(*ref, number(2));
            }
            if (verb == "glide" && args.size() == 3) {
                return StartGlide(*ref, number(2));
            }
            if (verb == "rays" && args.size() == 4) {
                return CastAcross(*ref, number(2), number(3));
            }
            if (verb == "floor" && args.size() == 4) {
                return MeasureFloor(*ref, number(2), number(3));
            }
            if (verb == "walk" && args.size() == 4) {
                return StartWalk(*ref, number(2), args[3] == "push");
            }
            return usage;
        }

        // Runs what the test script has asked for, in the form that Send-MailboxCommand of its live tools expects.
        void ReadCommands(double nowMs)
        {
            constexpr double kEveryMs = 100.0;
            static double    lastMs = 0.0;
            if (nowMs - lastMs < kEveryMs) {
                return;
            }
            lastMs = nowMs;
            const auto log = SFSE::log::log_directory();
            if (!log) {
                return;
            }
            const auto      folder = log->parent_path() / "OSFAirlockProof";
            const auto      asked = folder / "commands.txt";
            const auto      taken = folder / "commands.processing";
            std::error_code error;
            std::filesystem::rename(asked, taken, error);
            if (error) {
                return;
            }
            std::ifstream in{ taken };
            std::string   replies;
            for (std::string line; std::getline(in, line);) {
                std::istringstream             words{ line };
                const std::vector<std::string> args{ std::istream_iterator<std::string>{ words }, {} };
                if (!args.empty()) {
                    while (!line.empty() && line.back() == '\r') {
                        line.pop_back();
                    }
                    replies += std::format(">>> {}\n{}", line, Execute(args));
                }
            }
            in.close();
            std::ofstream{ folder / "responses.log", std::ios::app } << replies;
            std::filesystem::remove(taken, error);
        }

        void MoveWalkOn(double nowMs)
        {
            constexpr double kLongestMs = 6000.0;
            constexpr double kLogEveryMs = 50.0;
            constexpr float  kFellMeters = -1.5f;
            constexpr float  kPushMetersPerSecond = 1.6f;
            constexpr float  kGlideHeightMeters = 0.1f;

            auto* const player = RE::PlayerCharacter::GetSingleton();
            if (!g_walk || !player) {
                return;
            }
            auto& walk = *g_walk;
            if (walk.startMs == 0.0) {
                walk.startMs = nowMs;
            }
            const double ms = nowMs - walk.startMs;
            const auto   pos = player->GetPosition();
            const auto   at = walk.door.FromWorld({ pos.x, pos.y, pos.z });
            if (nowMs - walk.lastLogMs >= kLogEveryMs) {
                walk.lastLogMs = nowMs;
                REX::INFO("[Airlock] WALK ms={:.0f} at=({:.2f},{:.2f},{:.2f})", ms, at.x, at.y, at.z);
            }
            if (walk.isForward ? at.x >= walk.toX : at.x <= walk.toX) {
                StopWalk("arrived", at, ms);
            } else if (at.z < kFellMeters) {
                StopWalk("fell", at, ms);
            } else if (ms > kLongestMs) {
                StopWalk("stuck", at, ms);
            } else if (walk.isPush) {
                const auto  velocity = Engine::GetActorVelocity(*player).value_or(Vec3{});
                const float speed = walk.isForward ? kPushMetersPerSecond : -kPushMetersPerSecond;
                (void)Engine::SetActorVelocity(*player, { walk.door.out.x * speed, walk.door.out.y * speed, velocity.z });
            } else if (walk.isGlide) {
                const float seconds = walk.lastFrameMs > 0.0 ? static_cast<float>((nowMs - walk.lastFrameMs) / 1000.0) : 0.0f;
                walk.glideX += (walk.isForward ? kPushMetersPerSecond : -kPushMetersPerSecond) * seconds;
                (void)Engine::SetPlayerPositionSafe(player, walk.door.ToWorld({ walk.glideX, 0.0f, kGlideHeightMeters }));
            } else {
                Engine::SetPlayerAutoMove(true);
            }
            if (g_walk) {
                g_walk->lastFrameMs = nowMs;
            }
        }
    }

    void OnFrame()
    {
        const double nowMs = Engine::NowMs();
        ReadCommands(nowMs);
        MoveWalkOn(nowMs);
    }
}
