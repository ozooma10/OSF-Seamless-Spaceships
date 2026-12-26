#include "LadderClimb.h"

#include "EngineBindings.h"
#include "EngineSceneWalk.h"
#include "HatchMath.h"
#include "LadderApproach.h"
#include "LadderCamera.h"
#include "LadderRoutes.h"

#include "RE/P/ThirdPersonState.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace OSF::Seamless::LadderClimb
{
    namespace
    {
        namespace IDs = Engine::IDs;

        // The layouts and offsets below were read from Starfield.exe 1.16.244.0 and hold for that version only.
        constexpr std::ptrdiff_t kManagerRoutes = 0x18;
        constexpr std::ptrdiff_t kManagerLock = 0x118;
        constexpr std::ptrdiff_t kManagerVersion = 0x178;
        constexpr float          kEndless = std::numeric_limits<float>::infinity();

        struct Location
        {
            RE::NiPoint3  pos{};                    // 00
            std::uint32_t origin{ 0xFFFFFFFFu };    // 0C - pos is absolute
            void*         navMeshInfo{ nullptr };   // 10 - counted
            void*         navMeshOwner{ nullptr };  // 18 - counted
            std::uint64_t triangle{ ~0ull };        // 20 - none
            std::uint32_t flags{ 0u };              // 28
            std::uint32_t pad2C{ 0u };              // 2C
        };
        static_assert(sizeof(Location) == 0x30);

        // One climb of the ref, as ExtraTraversalData holds it.
        struct TraversalEntry
        {
            std::uint64_t unk00[2]{};            // 00
            RE::TESForm*  traversal{ nullptr };  // 10
            RE::NiPoint3  start{};               // 18
            RE::NiPoint3  end{};                 // 24
            float         startHeading{ 0.0f };  // 30
            float         endHeading{ 0.0f };    // 34
            float         unk38{ kEndless };     // 38
            float         unk3C{ kEndless };     // 3C
            std::uint32_t unk40{ 0u };           // 40
            std::uint32_t pad44{ 0u };           // 44
        };
        static_assert(sizeof(TraversalEntry) == 0x48);

        // BSPathingTraversal. The game destroys and frees it when the last reference goes.
        struct Route
        {
            std::uintptr_t vtable{ 0u };                    // 00
            std::uint32_t  refCount{ 1u };                  // 08
            std::uint32_t  unk0C{ 0xFFFFFFFFu };            // 0C
            std::uint32_t  refFormId{ 0u };                 // 10
            std::uint32_t  traversalFormId{ 0u };           // 14
            std::uint32_t  entryIndex{ 0u };                // 18
            std::uint32_t  unk1C{ 0u };                     // 1C
            std::uint16_t  traversalIndex{ 0u };            // 20
            std::uint16_t  unk22{ 0u };                     // 22
            std::uint32_t  unk24[4]{};                      // 24
            std::uint32_t  pad34{ 0u };                     // 34
            Location       start{};                         // 38
            Location       end{};                           // 68
            float          startHeading{ 0.0f };            // 98
            float          endHeading{ 0.0f };              // 9C
            float          clearance[2]{ 2.0f, 2.0f };      // A0
            float          unkA8[2]{ kEndless, kEndless };  // A8
        };
        static_assert(sizeof(Route) == 0xB0);
        static_assert(offsetof(Route, start) == 0x38 && offsetof(Route, startHeading) == 0x98);

        // How one set of animations does one kind of climb.
        struct RouteData
        {
            RE::TESForm* clip;         // 00
            RE::NiPoint3 unk08;        // 08
            RE::NiPoint3 startDir;     // 14
            RE::NiPoint3 endDir;       // 20
            float        startMeters;  // 2C
            float        endMeters;    // 30
        };
        static_assert(offsetof(RouteData, endMeters) == 0x30);

        // One kind of climb, with a RouteData for every set of animations that has it.
        struct TraversalKind
        {
            std::uint64_t unk00;            // 00
            std::byte     dataTable[0x40];  // 08
            std::byte*    dataEntries;      // 48
            std::uint64_t dataCapacity;     // 50 - also the index of an entry that is not there
        };
        static_assert(offsetof(TraversalKind, dataCapacity) == 0x50);

        // A set of animations in the player's graph, which holds those for first and for third person side by side.
        struct AnimationSet
        {
            std::uint64_t     key;            // 00
            RE::BSFixedString name;           // 08
            std::uint8_t      users;          // 10
            std::uint8_t      ready;          // 11
            std::uint8_t      unk12;          // 12
            std::uint8_t      isFirstPerson;  // 13
            std::uint32_t     pad14;          // 14
        };
        static_assert(sizeof(AnimationSet) == 0x18);

        struct ChosenData
        {
            std::uint32_t formId;
            RE::NiPoint3  unk04;
        };

        struct FloorPoint
        {
            void*         navMeshInfo;  // 00
            std::uint16_t triangle;     // 08
            RE::NiPoint3  pos;          // 0C
        };
        static_assert(sizeof(FloorPoint) == 0x18);

        struct CheckContext
        {
            TraversalKind* kind;        // 00
            ChosenData*    chosen;      // 08
            Location*      start;       // 10
            Location*      end;         // 18
            Route*         route;       // 20
            std::uint64_t  unk28[7];    // 28
            bool*          succeeded;   // 60
            FloorPoint*    startFloor;  // 68
            FloorPoint*    endFloor;    // 70
        };
        static_assert(offsetof(CheckContext, succeeded) == 0x60);

        // A climb that has not started yet. The times are 0 until they are known.
        struct WaitingClimb
        {
            std::uint32_t               hatchId{ 0u };
            LadderShape                 ladder{};
            double                      viewAskedMs{ 0.0 };  // when it had to wait for third person
            double                      firstTryMs{ 0.0 };   // at the top, where it may take more than one
            double                      nextTryMs{ 0.0 };
            std::optional<RE::NiPoint3> footBelow{};  // while the player waits at the top, with nothing under them
            WayAroundLadder             wayAround{};  // both at the foot, one after the other
            LadderApproach              approach{};
            bool                        isInFront{ false };
            bool                        isWalking{ false };
        };

        struct ActiveClimb
        {
            double               startedMs;
            RE::NiPoint3         foot;
            LadderShape          ladder;
            LadderClimbTrack     track;
            std::optional<float> wantedHeading;  // of the view, until it is there
            ViewTurn             viewTurn{};
        };

        // For the game's check of a climb and the camera's update, which run on other threads as well.
        std::atomic<std::uint32_t> g_ladderId{ 0u };  // the hatch while it is a ladder
        std::atomic<double>        g_cameraMs{ 0.0 };  // when the ladder last had the camera
        std::atomic<CameraPlace>   g_cameraPlace{};

        // Only touched on the game thread.
        std::optional<WaitingClimb> g_waiting;
        std::optional<ActiveClimb>  g_climb;

        [[nodiscard]] std::byte* GetTraversalManager()
        {
            static const REL::Relocation<std::byte**> manager{ REL::ID(IDs::TraversalManagerPtr) };
            return *manager;
        }

        // Null when that set of animations does not have that kind of climb.
        [[nodiscard]] const RouteData* FindRouteData(const TraversalKind& kind, std::uint64_t setKey)
        {
            constexpr std::size_t kEntrySize = 0x48;
            constexpr std::size_t kEntryValue = 0x08;
            static const REL::Relocation<std::uint64_t(const void*, const std::uint64_t*)> find{ REL::ID(IDs::TraversalFindRouteData) };
            const auto index = find(kind.dataTable, &setKey);
            return index == kind.dataCapacity ? nullptr :
                                                reinterpret_cast<const RouteData*>(kind.dataEntries + index * kEntrySize + kEntryValue);
        }

        // The game's check of one climb, run when somebody is about to use it. It returns 0 when the climb is possible and 1
        // to try the next set of animations. The routes of the hatch have no floor, so for them the check only picks the
        // clip and gives up. This then fills in the places the game would have worked out.
        struct RouteCheck
        {
            static std::uint32_t Modified(CheckContext* context, const std::uint64_t* setKey)
            {
                const auto result = Original(context, setKey);
                const auto ladderId = g_ladderId.load();
                if (ladderId == 0u || context->route->refFormId != ladderId || *context->succeeded || context->chosen->formId == 0u) {
                    return result;
                }
                const auto* const data = FindRouteData(*context->kind, *setKey);
                if (!data) {
                    return result;
                }
                const LadderRoute route{
                    .traversalFormId = context->route->traversalFormId,
                    .start = ToVec3(context->route->start.pos),
                    .end = ToVec3(context->route->end.pos),
                    .startHeading = context->route->startHeading,
                    .endHeading = context->route->endHeading
                };
                context->startFloor->pos = context->route->start.pos;
                context->endFloor->pos = ToNiPoint3(ComputeLadderExit(route, ToVec3(data->endDir), data->endMeters));
                *context->succeeded = true;
                return 0u;
            }

            static inline REL::THook Original{ REL::ID(IDs::TraversalCheckRoute), Engine::Offsets::kCheckRouteDataCall, Modified };
        };

        // Turns the camera to its side before the game looks for things in the way, so that it still stops at them. The view
        // keeps its direction. Other cameras come through here too, such as the one for a player who does nothing for a while.
        struct CameraTurn
        {
            static void Modified(RE::ThirdPersonState* state, const void* target)
            {
                constexpr double  kReleasedMs = 100.0;
                constexpr double  kLongestFrameMs = 50.0;
                constexpr double  kRadiansPerMs = 0.0009;  // 30 degrees in 0.6 s
                const double      nowMs = Engine::NowMs();
                const double      passedMs = std::min(nowMs - std::exchange(s_lastMs, nowMs), kLongestFrameMs);
                const bool        isHeld = nowMs - g_cameraMs.load() < kReleasedMs;
                const auto* const camera = RE::PlayerCamera::GetSingleton();
                const auto* const player = RE::PlayerCharacter::GetSingleton();
                if ((isHeld || s_turn != 0.0f) && player && camera && camera->IsInThirdPerson() && camera->currentState == state) {
                    const auto  playerPos = ToVec3(player->GetPosition());
                    const auto  cameraPos = ToVec3(state->cameraPosition);
                    const auto  longestStep = static_cast<float>(passedMs * kRadiansPerMs);
                    const float wanted = isHeld ? ComputeCameraTurn(playerPos, player->GetAngleZ(), cameraPos, g_cameraPlace.load()) : 0.0f;
                    s_turn += std::clamp(wanted - s_turn, -longestStep, longestStep);
                    state->cameraPosition = ToNiPoint3(TurnCamera(playerPos, cameraPos, s_turn));
                }
                Original(state, target);
            }

            static inline REL::THook Original{ REL::ID(IDs::ThirdPersonPlaceCamera), Engine::Offsets::kPlaceCameraKeepClearCall, Modified };

        private:
            static inline double s_lastMs = 0.0;
            static inline float  s_turn = 0.0f;
        };

        // A view of the player's puts the camera into its place. Where that is far from the last frame because the view has
        // changed or a climb has started or ended, the camera now glides there.
        class ViewGlide
        {
        public:
            // Another mod may be in the same place, as OSF Locomotion is in third person. It goes first, and the glide starts
            // from what it made of the view.
            template <class Hook>
            static void Run(void* view, void* nextView)
            {
                constexpr double  kLongestMs = 1000.0;  // since the ladder has had the camera. A change of cells takes a while
                const auto* const camera = RE::PlayerCamera::GetSingleton();
                const auto* const player = RE::PlayerCharacter::GetSingleton();
                auto* const       root = camera ? camera->cameraRoot.get() : nullptr;
                if (!root || !player) {
                    Hook::Original(view, nextView);
                    return;
                }
                const auto shown = ReadPose(*root, s_last);
                Hook::Original(view, nextView);

                const Frame now{
                    .view = view, .isClimbing = player->unk10A8 != 0u, .playerPos = ToVec3(player->GetPosition()), .heading = player->GetAngleZ()
                };
                const auto nowMs = Engine::NowMs();
                const bool hasChanged = s_last.view && (now.view != s_last.view || now.isClimbing != s_last.isClimbing);
                s_last = now;
                if (hasChanged && nowMs - g_cameraMs.load() < kLongestMs) {
                    s_glide.Start(shown, nowMs);
                }
                if (s_glide.IsUnderWay(nowMs)) {
                    const auto wanted = ReadPose(*root, now);
                    Show(*root, wanted, s_glide.ComputePose(wanted, nowMs));
                }
            }

        private:
            struct Frame
            {
                void* view{ nullptr };
                bool  isClimbing{ false };
                Vec3  playerPos{};
                float heading{ 0.0f };
            };

            [[nodiscard]] static CameraAxes ReadAxes(const RE::NiAVObject& root)
            {
                const auto axis = [&](std::size_t i) {
                    return Vec3{ root.local.rotate[i][0], root.local.rotate[i][1], root.local.rotate[i][2] };
                };
                return CameraAxes{ .right = axis(0), .ahead = axis(1), .up = axis(2) };
            }

            [[nodiscard]] static CameraPose ReadPose(const RE::NiAVObject& root, const Frame& frame)
            {
                return ComputeCameraPose(ToVec3(root.local.translate), ReadAxes(root), frame.playerPos, frame.heading);
            }

            // What the view itself does at the end of its update. The root has no parent.
            static void Show(RE::NiAVObject& root, const CameraPose& wanted, const CameraPose& pose)
            {
                const auto axes = TurnCameraAxes(ReadAxes(root), pose.yaw - wanted.yaw, pose.pitch - wanted.pitch);
                for (std::size_t i = 0u; const auto& axis : { axes.right, axes.ahead, axes.up }) {
                    root.local.rotate[i][0] = axis.x;
                    root.local.rotate[i][1] = axis.y;
                    root.local.rotate[i][2] = axis.z;
                    ++i;
                }
                root.local.translate = ToNiPoint3(ComputeCameraPos(pose, s_last.playerPos, s_last.heading));
                Engine::UpdateNow(root);
            }

            static inline Frame       s_last{};
            static inline CameraGlide s_glide{};
        };

        struct FirstPersonUpdate
        {
            static void Modified(void* view, void* nextView) { ViewGlide::Run<FirstPersonUpdate>(view, nextView); }

            static inline REL::THookVFT Original{ RE::VTABLE::FirstPersonState[0], Engine::Offsets::kFirstPersonUpdateVtableSlot, Modified };
        };

        struct ThirdPersonUpdate
        {
            static void Modified(void* view, void* nextView) { ViewGlide::Run<ThirdPersonUpdate>(view, nextView); }

            static inline REL::THookVFT Original{ RE::VTABLE::ThirdPersonState[0], Engine::Offsets::kThirdPersonUpdateVtableSlot, Modified };
        };

        // The game looks only on the player's side for things in the way of the camera, and what is beyond the opening is not
        // among them. This pulls the camera in as something in its way would. The game lets it out again by itself, a
        // little more every frame, as soon as nobody holds it.
        void PullCameraIn(const RE::PlayerCharacter& player, const CameraPlace& place, float longestStep)
        {
            auto* const camera = RE::PlayerCamera::GetSingleton();
            if (place.amount == 0.0f || !camera || !camera->IsInThirdPerson()) {
                return;
            }
            auto&       state = *static_cast<RE::ThirdPersonState*>(camera->currentState);
            const float wanted = ComputeCameraShare(ToVec3(player.GetPosition()), ToVec3(state.cameraPositionBeforeCollision), place);
            state.collisionBoomScale += std::clamp(wanted - state.collisionBoomScale, -longestStep, longestStep);
            state.collisionBoomSpeed = 0.0f;
        }

        void HoldCamera(const RE::PlayerCharacter& player, const CameraPlace& place, double nowMs)
        {
            constexpr double kAllTheWayMs = 300.0;
            constexpr double kLongestFrameMs = 50.0;
            const double     passedMs = std::min(nowMs - g_cameraMs.exchange(nowMs), kLongestFrameMs);
            g_cameraPlace.store(place);
            PullCameraIn(player, place, static_cast<float>(passedMs / kAllTheWayMs));
        }

        // The view the game goes by when it picks the sets of animations.
        [[nodiscard]] bool IsInThirdPerson(const RE::PlayerCharacter& player)
        {
            constexpr std::ptrdiff_t kViewFlags = 0x112A;  // past what CommonLibSF has of the player
            constexpr auto           kThirdPerson = std::byte{ 0x08 };
            return (reinterpret_cast<const std::byte*>(&player)[kViewFlags] & kThirdPerson) != std::byte{};
        }

        // Whether the game has one for a climb, which it only looks for among those of third person.
        [[nodiscard]] bool HasThirdPersonAnimations(const RE::PlayerCharacter& player)
        {
            constexpr std::ptrdiff_t kPlayerGraphs = 0x228;
            constexpr std::ptrdiff_t kGraphsData = 0x08;
            constexpr std::ptrdiff_t kDataSetCount = 0x258;
            constexpr std::ptrdiff_t kDataSets = 0x260;
            const auto* const        graphs = *reinterpret_cast<const std::byte* const*>(reinterpret_cast<const std::byte*>(&player) + kPlayerGraphs);
            const auto* const        data = graphs ? *reinterpret_cast<const std::byte* const*>(graphs + kGraphsData) : nullptr;
            if (!data) {
                return false;
            }
            const std::span sets{ *reinterpret_cast<const AnimationSet* const*>(data + kDataSets),
                *reinterpret_cast<const std::uint32_t*>(data + kDataSetCount) };
            return std::ranges::any_of(sets, [](const AnimationSet& set) { return set.users != 0u && set.ready != 0u && set.isFirstPerson == 0u; });
        }

        // The game has climbs in third person only. Before somebody in first person uses a ladder it switches the view (ID
        // 102688), and this does the same. False while the switch is still going on.
        [[nodiscard]] bool IsViewReady(WaitingClimb& waiting, const RE::PlayerCharacter& player, const CameraPlace& place, double nowMs)
        {
            constexpr double kLongestMs = 1000.0;
            if (waiting.viewAskedMs == 0.0) {
                auto* const camera = RE::PlayerCamera::GetSingleton();
                if (IsInThirdPerson(player) || !camera) {
                    return true;
                }
                camera->SetCameraState(RE::CameraState::kThirdPerson);
                PullCameraIn(player, place, 1.0f);  // at once, as there is no view from behind yet
                waiting.viewAskedMs = nowMs;
            }
            return (IsInThirdPerson(player) && HasThirdPersonAnimations(player)) || nowMs - waiting.viewAskedMs >= kLongestMs;
        }

        // The game does this itself when a climb ends, but not for one that never started.
        void ReturnToFirstPerson()
        {
            static const REL::Relocation<void(RE::PlayerCamera*)> popState{ REL::ID(IDs::PlayerCameraPopState) };
            if (auto* const camera = RE::PlayerCamera::GetSingleton()) {
                popState(camera);
            }
        }

        // The game walks the player there too.
        [[nodiscard]] std::optional<float> ReadViewHeading()
        {
            const auto* const camera = RE::PlayerCamera::GetSingleton();
            if (!camera || !camera->cameraRoot) {
                return std::nullopt;
            }
            const auto& ahead = camera->cameraRoot->world.rotate[1];
            return std::atan2(ahead[0], ahead[1]);
        }

        // As the game does when the player looks around. In first person, and with a weapon drawn in third, that turns the player
        // as well, which must not happen on a ladder.
        void TurnView(RE::PlayerCharacter& player, float radians)
        {
            static const REL::Relocation<void(RE::Actor*, float)> setHeading{ REL::ID(IDs::Actor_SetHeading) };
            const bool  isClimbing = player.unk10A8 != 0u;
            auto* const camera = RE::PlayerCamera::GetSingleton();
            auto* const state = camera && camera->IsInThirdPerson() ? static_cast<RE::ThirdPersonState*>(camera->currentState) : nullptr;
            if (state && state->freeRotationEnabled && (state->freeRotationIsAbsolute || isClimbing)) {
                // Outside of climbs the game and OSF Locomotion can each set the first again from the second before the next picture.
                state->freeRotation.x += radians;
                state->currentYaw += radians;
            } else if (!isClimbing) {
                setHeading(&player, player.GetAngleZ() + radians);
            }
        }

        void SetWalking(WaitingClimb& waiting, bool shouldWalk)
        {
            if (shouldWalk || waiting.isWalking) {
                Engine::SetPlayerAutoMove(shouldWalk);
            }
            waiting.isWalking = shouldWalk;
        }

        // Walks the player towards the ladder while they are too far from it.
        [[nodiscard]] bool IsWalkingCloser(WaitingClimb& waiting, const RE::NiPoint3& pos, const RE::NiPoint3& foot, double nowMs)
        {
            const auto heading = ReadViewHeading();
            const auto offset = foot - pos;
            SetWalking(waiting, heading && waiting.approach.ShouldWalk(std::hypot(offset.x, offset.y),
                                               WrapAnglePi(std::atan2(offset.x, offset.y) - *heading), nowMs));
            return waiting.isWalking;
        }

        // Walks a player who is behind the ladder to its front.
        [[nodiscard]] WayAroundLadder::State WalkAround(
            WaitingClimb& waiting, RE::PlayerCharacter& player, const RE::TESObjectREFR& hatch, double nowMs)
        {
            const auto heading = ReadViewHeading();
            const auto step = heading ? waiting.wayAround.Advance(
                                            ToVec3(hatch.GetPosition()), hatch.GetAngleZ(), ToVec3(player.GetPosition()), *heading, nowMs) :
                                        WayAroundLadder::Step{ .state = WayAroundLadder::State::kBlocked };
            if (step.state == WayAroundLadder::State::kUnderWay) {
                TurnView(player, step.turnRadians);
            }
            SetWalking(waiting, step.shouldWalk);
            return step.state;
        }

        // Somebody who has come round the ladder looks away from it. This goes on turning their view while they climb.
        void TurnViewToLadder(ActiveClimb& climb, RE::PlayerCharacter& player, double nowMs)
        {
            constexpr double kLongestMs = 2000.0;
            constexpr float  kThereRadians = 0.03f;
            const auto       heading = climb.wantedHeading ? ReadViewHeading() : std::nullopt;
            if (!heading) {
                return;
            }
            const float off = WrapAnglePi(*climb.wantedHeading - *heading);
            TurnView(player, climb.viewTurn.Advance(off, nowMs));
            if (std::fabs(off) < kThereRadians || nowMs - climb.startedMs > kLongestMs) {
                climb.wantedHeading.reset();
            }
        }

        // The game ends a climb half a second after the player has stepped off, when the animation is over. Until then the climb
        // would go on inside the ship. This does what moving the player and the end of the animation do, in that order, and
        // brings first person back.
        void EndClimb(RE::PlayerCharacter& player)
        {
            static const REL::Relocation<void(RE::Actor*)> cancelTraversal{ REL::ID(IDs::Actor_CancelTraversal) };
            cancelTraversal(&player);
            player.Unk_180();  // what TraversalFinishedHandler calls (ID 102670 for the player)
        }

        // For a climber who is still on the rungs. The cancelling only asks the animation to leave the ladder once its step is
        // over. Until then it takes them back to the rung, wherever they are by now, and they have neither collision nor
        // gravity.
        void EndClimbOnRungs(RE::PlayerCharacter& player)
        {
            // Of the climb at PlayerCharacter+0x10A8. Without it the cancelling does not ask, because the animation could keep
            // the request for the next climb.
            constexpr std::ptrdiff_t kHasStarted = 0x45;
            reinterpret_cast<std::byte*>(player.unk10A8)[kHasStarted] = std::byte{ 0 };
            EndClimb(player);
            (void)player.NotifyAnimationGraphImpl("LadderEnd");
        }

        // The game follows the walkable floor of a route when it takes the route away again, so every route needs some. Any
        // will do, as nothing looks at where on it the route would be.
        class FloorAnchor
        {
        public:
            FloorAnchor(RE::TESObjectCELL& cell, const RE::NiPoint3& around)
            {
                constexpr int   kDirections = 8;
                constexpr float kStepMeters = 3.0f;
                constexpr float kFarthestMeters = 30.0f;
                if (TryAt(cell, around)) {
                    return;
                }
                for (float radius = kStepMeters; radius <= kFarthestMeters; radius += kStepMeters) {
                    for (int i = 0; i < kDirections; ++i) {
                        const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / kDirections;
                        if (TryAt(cell, { around.x + radius * std::sin(angle), around.y + radius * std::cos(angle), around.z })) {
                            return;
                        }
                    }
                }
            }
            ~FloorAnchor() { Release(); }
            FloorAnchor(const FloorAnchor&) = delete;
            FloorAnchor& operator=(const FloorAnchor&) = delete;

            [[nodiscard]] bool IsFound() const noexcept { return m_location.navMeshInfo != nullptr; }

            [[nodiscard]] Location MakeLocation(const RE::NiPoint3& pos) const noexcept
            {
                AddReference(m_location.navMeshInfo);
                AddReference(m_location.navMeshOwner);
                return Location{ .pos = pos, .navMeshInfo = m_location.navMeshInfo, .navMeshOwner = m_location.navMeshOwner };
            }

        private:
            static void AddReference(void* object) noexcept
            {
                constexpr std::ptrdiff_t kRefCount = 0x08;
                if (object) {
                    (void)std::atomic_ref{ *reinterpret_cast<std::uint32_t*>(static_cast<std::byte*>(object) + kRefCount) }.fetch_add(1u);
                }
            }

            [[nodiscard]] bool TryAt(RE::TESObjectCELL& cell, const RE::NiPoint3& pos)
            {
                using BuildFn = Location*(void*, Location*, const RE::NiPoint3*, RE::TESObjectCELL*, RE::TESWorldSpace*);
                constexpr std::ptrdiff_t                             kInfoMap = 0x78;
                static const REL::Relocation<BuildFn>                build{ REL::ID(IDs::PathingBuildLocation) };
                static const REL::Relocation<void**>                 builder{ REL::ID(IDs::PathingLocationBuilderPtr) };
                static const REL::Relocation<bool(Location*, void*)> resolve{ REL::ID(IDs::PathingResolveLocation) };
                static const REL::Relocation<std::byte**>            navMeshes{ REL::ID(IDs::NavMeshInfoMapsPtr) };
                if (!*builder || !*navMeshes) {
                    return false;
                }
                (void)build(*builder, &m_location, &pos, &cell, cell.cellWorldspace);
                if (resolve(&m_location, *navMeshes + kInfoMap) && m_location.navMeshInfo) {
                    return true;
                }
                Release();
                return false;
            }

            void Release()
            {
                static const REL::Relocation<void(Location*)> destroy{ REL::ID(IDs::PathingDestroyLocation) };
                destroy(&m_location);
            }

            Location m_location{};
        };

        [[nodiscard]] RE::TESObjectREFR* FindHatch(std::uint32_t hatchId)
        {
            auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(hatchId);
            return ref && !ref->IsDeleted() && ref->parentCell ? ref : nullptr;
        }

        struct LadderTraversal
        {
            RE::TESForm*  form{ nullptr };
            std::uint16_t index{ 0u };
        };
        using LadderTraversals = std::array<LadderTraversal, std::tuple_size_v<LadderRouteSet>>;

        // Nothing when one of the forms is not a ladder climb.
        [[nodiscard]] std::optional<LadderTraversals> FindTraversals(const LadderRouteSet& routes)
        {
            constexpr std::ptrdiff_t kType = 0x38;  // of BGSTraversal
            constexpr std::ptrdiff_t kIndex = 0x48;
            constexpr std::uint32_t  kLadder = 4u;
            LadderTraversals         traversals{};
            for (std::size_t i = 0u; i < routes.size(); ++i) {
                auto* const       form = RE::TESForm::LookupByID(routes[i].traversalFormId);
                const auto* const bytes = reinterpret_cast<const std::byte*>(form);
                if (!form || !form->Is(RE::FormType::kTRAV) || *reinterpret_cast<const std::uint32_t*>(bytes + kType) != kLadder) {
                    return std::nullopt;
                }
                traversals[i] = { form, *reinterpret_cast<const std::uint16_t*>(bytes + kIndex) };
            }
            return traversals;
        }

        // Hands the route to the game, which then owns it.
        void InsertRoute(std::byte* manager, const LadderRoute& route, std::uint16_t traversalIndex, std::uint32_t entryIndex,
            std::uint32_t refId, const FloorAnchor& anchor)
        {
            static const REL::Relocation<std::uint32_t*>                             refObjectCount{ REL::ID(IDs::PathingRefObjectCount) };
            static const REL::Relocation<void(void*, const std::uint32_t*, Route**)> insert{ REL::ID(IDs::TraversalInsertRoute) };

            auto* created = std::construct_at(RE::malloc<Route>());
            created->vtable = RE::VTABLE::BSPathingTraversal[0].address();
            created->refFormId = refId;
            created->traversalFormId = route.traversalFormId;
            created->entryIndex = entryIndex;
            created->traversalIndex = traversalIndex;
            created->start = anchor.MakeLocation(ToNiPoint3(route.start));
            created->end = anchor.MakeLocation(ToNiPoint3(route.end));
            created->startHeading = route.startHeading;
            created->endHeading = route.endHeading;
            (void)std::atomic_ref{ *refObjectCount }.fetch_add(1u);

            {
                const RE::BSAutoWriteLock lock{ *reinterpret_cast<RE::BSReadWriteLock*>(manager + kManagerLock) };
                insert(manager + kManagerRoutes, &refId, &created);
                ++*reinterpret_cast<std::uint32_t*>(manager + kManagerVersion);
            }
            (void)std::atomic_ref{ created->refCount }.fetch_sub(1u);  // the game has taken its own reference
        }

        // Makes the game treat the hatch as a ladder of that height. Says what is in the way, or nothing when it has worked.
        [[nodiscard]] std::string_view AddRoutes(RE::TESObjectREFR& hatch, RE::TESObjectCELL& cell, float height)
        {
            auto* const manager = GetTraversalManager();
            if (!manager || !hatch.extraDataList) {
                return "there is nothing to add the routes to";
            }
            if (hatch.extraDataList->HasType(RE::ExtraDataType::kTraversalData)) {
                return "the hatch has routes already";
            }
            const auto routes = BuildLadderRoutes(ToVec3(hatch.GetPosition()), hatch.GetAngleZ(), height);
            const auto traversals = FindTraversals(routes);
            if (!traversals) {
                return "a form is not a ladder climb";
            }
            const FloorAnchor anchor{ cell, hatch.GetPosition() };
            if (!anchor.IsFound()) {
                return "there is no walkable floor around the hatch";
            }

            static const REL::Relocation<void(RE::ExtraDataList*, void*, const TraversalEntry*)> addTraversalData{
                REL::ID(IDs::ExtraDataListAddTraversal)
            };
            for (std::size_t i = 0u; i < routes.size(); ++i) {
                const TraversalEntry entry{
                    .traversal = (*traversals)[i].form,
                    .start = ToNiPoint3(routes[i].start),
                    .end = ToNiPoint3(routes[i].end),
                    .startHeading = routes[i].startHeading,
                    .endHeading = routes[i].endHeading
                };
                addTraversalData(hatch.extraDataList.get(), nullptr, &entry);
                InsertRoute(manager, routes[i], (*traversals)[i].index, static_cast<std::uint32_t>(i), hatch.GetFormID(), anchor);
            }
            g_ladderId.store(hatch.GetFormID());
            return {};
        }

        // The hatch is an ordinary one again.
        void RemoveRoutes()
        {
            auto* const hatch = FindHatch(g_ladderId.exchange(0u));
            if (!hatch || !hatch->extraDataList) {
                return;
            }
            static const REL::Relocation<void(void*, RE::TESObjectREFR*)> unregisterRef{ REL::ID(IDs::TraversalUnregisterRef) };
            static const REL::Relocation<bool(RE::ExtraDataList*, RE::ExtraDataType, RE::TESObjectREFR*)> removeExtraData{
                REL::ID(IDs::ExtraDataListRemove)
            };
            if (auto* const manager = GetTraversalManager()) {
                unregisterRef(manager, hatch);
            }
            (void)removeExtraData(hatch->extraDataList.get(), RE::ExtraDataType::kTraversalData, hatch);
        }

        // The game lets a climber step off at the height of the ladder's model, and the rungs of the hatch outside end at 3 m.
        // The rest of them belong to the hatch inside. So this has to be told where the top is, after a climb has started.
        void SetTop(const RE::PlayerCharacter& player, float topZ)
        {
            // Of the climb at PlayerCharacter+0x10A8, which CommonLibSF does not have.
            constexpr std::ptrdiff_t kWayUp = 0x48;
            constexpr std::ptrdiff_t kStepOffZ = 0x24;  // from here on
            constexpr std::ptrdiff_t kRoute = 0x28;
            constexpr std::ptrdiff_t kCanStepOff = 0x45;
            auto* const              wayUp = *reinterpret_cast<std::byte* const*>(player.unk10A8 + kWayUp);
            if (!wayUp || !*reinterpret_cast<void* const*>(wayUp + kRoute)) {
                REX::WARN("[Ladder] The climb has no way up, so it ends at the game's own height");
                return;
            }
            *reinterpret_cast<float*>(wayUp + kStepOffZ) = topZ - kRungMeters / 2.0f;
            wayUp[kCanStepOff] = std::byte{ 1 };
        }

        // Asks the game to take the player onto the ladder, which it only does from close by. Says why it has not, or nothing.
        [[nodiscard]] std::string_view StartClimb(RE::PlayerCharacter& player, RE::TESObjectREFR* hatch, float height)
        {
            static const REL::Relocation<bool(RE::PlayerCharacter*, RE::TESObjectREFR*)> startTraversal{ REL::ID(IDs::Player_StartTraversal) };
            if (!hatch || !player.parentCell) {
                return "the hatch is gone";
            }
            if (const auto obstacle = AddRoutes(*hatch, *player.parentCell, height); !obstacle.empty()) {
                return obstacle;
            }
            if (!startTraversal(&player, hatch) || player.unk10A8 == 0u) {
                RemoveRoutes();
                return "the game would not start it";
            }
            SetTop(player, hatch->GetPosition().z + height);
            return {};
        }

        // The change of cells has only just ended when a climb down is asked for, and the player may not be ready in that frame.
        [[nodiscard]] bool ShouldTryAgain(WaitingClimb& waiting, double nowMs) noexcept
        {
            constexpr double kLongestMs = 500.0;
            constexpr double kEveryMs = 100.0;
            if (waiting.firstTryMs == 0.0) {
                waiting.firstTryMs = nowMs;
            }
            waiting.nextTryMs = nowMs + kEveryMs;
            return nowMs - waiting.firstTryMs < kLongestMs;
        }

        // The hatch then works without a climb.
        [[nodiscard]] Progress GiveUpWaiting(const RE::NiPoint3& fromFoot, std::string_view obstacle)
        {
            REX::WARN("[Ladder] No climb at hatch 0x{:08X}, because {}. up={:.2f} aside={:.2f}", g_waiting->hatchId, obstacle, fromFoot.z,
                std::hypot(fromFoot.x, fromFoot.y));
            DropRequest();
            return Progress::kRefused;
        }

        [[nodiscard]] Progress AdvanceWaiting(RE::PlayerCharacter& player, double nowMs)
        {
            auto&       waiting = *g_waiting;
            const auto  pos = player.GetPosition();
            auto* const hatch = FindHatch(waiting.hatchId);
            const auto  foot = hatch ? hatch->GetPosition() : pos;
            const float up = pos.z - foot.z;
            const bool  isAtTop = up > waiting.ladder.height / 2.0f;
            waiting.isInFront = waiting.isInFront || isAtTop || !hatch || !waiting.ladder.standsFree ||
                                IsInFrontOfLadder(ToVec3(foot), hatch->GetAngleZ(), ToVec3(pos));
            // On the way around the ladder the camera stays where the game has it.
            const auto place = waiting.isInFront ? ComputeCameraPlace(up, waiting.ladder) : CameraPlace{};
            HoldCamera(player, place, nowMs);
            waiting.footBelow = isAtTop ? std::optional{ foot } : std::nullopt;
            if (nowMs < waiting.nextTryMs) {
                return Progress::kWaiting;
            }

            if (!waiting.isInFront) {
                // In third person already, or the view would turn in the first and then change to the third.
                const bool canSetOut = IsViewReady(waiting, player, place, nowMs);
                if (canSetOut && WalkAround(waiting, player, *hatch, nowMs) == WayAroundLadder::State::kBlocked) {
                    return GiveUpWaiting(pos - foot, "there is no way around the ladder");
                }
                return Progress::kWaiting;
            }
            if ((!isAtTop && IsWalkingCloser(waiting, pos, foot, nowMs)) || !IsViewReady(waiting, player, place, nowMs)) {
                return Progress::kWaiting;
            }

            if (const auto obstacle = StartClimb(player, hatch, waiting.ladder.height); !obstacle.empty()) {
                return isAtTop && ShouldTryAgain(waiting, nowMs) ? Progress::kWaiting : GiveUpWaiting(pos - foot, obstacle);
            }
            REX::INFO("[Ladder] Climbing {} at hatch 0x{:08X}, height={:.2f}", isAtTop ? "down" : "up", waiting.hatchId, waiting.ladder.height);
            g_climb = ActiveClimb{ .startedMs = nowMs,
                .foot = foot,
                .ladder = waiting.ladder,
                .track = LadderClimbTrack{ waiting.ladder.height },
                .wantedHeading = waiting.wayAround.FindClimbHeading(hatch->GetAngleZ()) };
            g_waiting.reset();
            return Progress::kUnderWay;
        }
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<RouteCheck, CameraTurn, FirstPersonUpdate, ThirdPersonUpdate>();
    }

    bool IsUpright(const RE::TESObjectREFR& hatch)
    {
        constexpr float kMostRadians = 0.02f;
        const auto      angle = hatch.GetAngle();
        return std::fabs(WrapAnglePi(angle.x)) < kMostRadians && std::fabs(WrapAnglePi(angle.y)) < kMostRadians;
    }

    void Request(std::uint32_t hatchId, const LadderShape& ladder)
    {
        DropRequest();
        if (!g_climb) {
            g_waiting = WaitingClimb{ .hatchId = hatchId, .ladder = ladder };
        }
    }

    void DropRequest()
    {
        const auto waiting = std::exchange(g_waiting, std::nullopt);
        if (waiting && waiting->isWalking) {
            Engine::SetPlayerAutoMove(false);
        }
        if (waiting && waiting->viewAskedMs != 0.0) {
            ReturnToFirstPerson();
        }
    }

    bool IsRequested()
    {
        return g_waiting.has_value();
    }

    bool IsUnderWay()
    {
        return g_climb.has_value();
    }

    Progress Advance(RE::PlayerCharacter& player)
    {
        const double nowMs = Engine::NowMs();
        if (g_waiting) {
            if (const auto progress = AdvanceWaiting(player, nowMs); progress != Progress::kUnderWay) {
                return progress;
            }
        }
        if (!g_climb) {
            return Progress::kNone;
        }

        const Vec3 fromFoot = ToVec3(player.GetPosition() - g_climb->foot);
        const bool isClimbing = player.unk10A8 != 0u;
        const bool hasSteppedOff = g_climb->track.HasSteppedOffAtTop(fromFoot);
        const bool hasReachedEnd = fromFoot.z >= g_climb->ladder.leaveMeters;
        if (isClimbing && !hasSteppedOff && !hasReachedEnd) {
            HoldCamera(player, ComputeCameraPlace(fromFoot.z, g_climb->ladder), nowMs);
            TurnViewToLadder(*g_climb, player, nowMs);
            return Progress::kUnderWay;
        }
        REX::INFO("[Ladder] Climb ended after {:.1f} s, steppedOff={} up={:.2f} highest={:.2f} aside={:.2f}",
            (nowMs - g_climb->startedMs) / 1000.0, hasSteppedOff, fromFoot.z, g_climb->track.GetHighest(), std::hypot(fromFoot.x, fromFoot.y));
        if (isClimbing && hasSteppedOff) {
            EndClimb(player);
        } else if (isClimbing) {
            EndClimbOnRungs(player);
        }
        RemoveRoutes();
        g_climb.reset();
        return Progress::kEnded;
    }

    void Stop()
    {
        auto foot = g_waiting ? g_waiting->footBelow : std::nullopt;
        DropRequest();
        const auto  climb = std::exchange(g_climb, std::nullopt);
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (climb && player && player->unk10A8 != 0u) {
            EndClimbOnRungs(*player);
            foot = climb->foot;
        }
        if (foot) {
            (void)Engine::SetPlayerPositionSafe(player, *foot);
        }
        if (climb) {
            RemoveRoutes();
        }
    }

    void Forget()
    {
        g_waiting.reset();
        g_climb.reset();
        g_ladderId.store(0u);
    }
}
