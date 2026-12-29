#include "LadderHatch.h"

#include "BayAirlock.h"
#include "Config.h"
#include "EngineBindings.h"
#include "HatchChanges.h"
#include "HatchPrompt.h"
#include "LadderClimb.h"
#include "LadderRoutes.h"
#include "ShipSubSceneManager.h"
#include "ShipTransitionController.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>
#include <ranges>
#include <string_view>
#include <utility>
#include <vector>

namespace OSF::Seamless::LadderHatch
{
    namespace
    {
        using Until = HatchChanges::Until;

        struct Lid
        {
            HatchLidMotion motion{};
            bool           isShown{ false };  // where it has come to rest
        };

        struct Hull
        {
            std::uint32_t    formId;
            std::string_view collision;
        };

        struct OpenHatch
        {
            Engine::HatchPair pair{};
            HatchShaft        shaft{};
            std::uint32_t     shipHandle{ 0u };
            std::uint32_t     shipFormId{ 0u };
            std::uint32_t     worldSpaceFormId{ 0u };  // outside. 0 when it is not known

            HatchOpenState state{ HatchOpenState::kOpening };
            bool           isPlayerInside{ false };
            bool           climbWhenOpen{ false };  // from inside, start climbing once the lid clears
            bool           isCrossing{ false };     // the cells are about to change
            bool           ownsInterior{ false };   // the player is outside, and the inside is only loaded for the hatch
            bool           staysLoaded{ false };    // the inside, once the hatch has shut
            bool           hasLetGo{ false };       // of the ladder, on the way up
            const char*    shutReason{ "" };

            Lid               outsideLid{};
            Lid               insideLid{};
            HatchChanges      changes{};
            std::vector<Hull> hulls{};
            bool              isOutsideClear{ false };
            bool              isInsideClear{ false };
            bool              isBayClear{ false };
            bool              isRoofOpen{ false };

            double            lastFrameMs{ 0.0 };
            float             sinceCrossingSec{ 1.0e6f };
            AirlockHatchWatch airlockWatch{};

            [[nodiscard]] Lid&          LidOn(bool isInside) noexcept { return isInside ? insideLid : outsideLid; }
            [[nodiscard]] std::uint32_t HatchOn(bool isInside) const noexcept { return isInside ? pair.insideFormId : pair.outsideFormId; }
        };

        // Only touched on the game thread.
        std::optional<OpenHatch> g_hatch;

        // What other threads need of it: prompts, the crosshair, and people who use a door.
        struct SharedView
        {
            Engine::HatchPair pair{};
            HatchShaft        shaft{};
            HatchOpenState    state{ HatchOpenState::kClosed };
            bool              isCrossing{ false };

            [[nodiscard]] bool IsReady() const noexcept { return state == HatchOpenState::kOpen && !isCrossing; }
        };
        std::mutex                g_viewMutex;
        std::optional<SharedView> g_view;

        std::atomic<bool> g_isForgotten{ false };
        std::atomic<bool> g_isCellGone{ false };

        [[nodiscard]] std::optional<SharedView> GetView()
        {
            std::scoped_lock lock{ g_viewMutex };
            return g_view;
        }

        void ShareView()
        {
            std::optional<SharedView> view;
            if (g_hatch) {
                view = SharedView{ g_hatch->pair, g_hatch->shaft, g_hatch->state, g_hatch->isCrossing };
            }
            std::scoped_lock lock{ g_viewMutex };
            g_view = view;
        }

        void Enter(HatchOpenState state)
        {
            g_hatch->state = state;
            ShareView();
        }

        void SetCrossing(bool isCrossing)
        {
            g_hatch->isCrossing = isCrossing;
            ShareView();
        }

        // Every way in from the game thread starts here.
        void DropIfForgotten()
        {
            if (g_isForgotten.exchange(false)) {
                g_hatch.reset();
                LadderClimb::Forget();
            }
        }

        [[nodiscard]] RE::TESObjectREFR* FindRef(std::uint32_t formId)
        {
            auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(formId);
            return ref && !ref->IsDisabled() && !ref->IsDeleted() ? ref : nullptr;
        }

        [[nodiscard]] RE::TESObjectREFR* FindLoadedRef(std::uint32_t formId)
        {
            auto* const ref = FindRef(formId);
            return ref && ref->Get3D(false) ? ref : nullptr;
        }

        [[nodiscard]] bool IsInside(const Engine::HatchPair& pair, const RE::PlayerCharacter& player)
        {
            return player.parentCell && player.parentCell->GetFormID() == pair.insideCellFormId;
        }

        [[nodiscard]] bool IsOutside(const OpenHatch& hatch, const RE::PlayerCharacter& player)
        {
            const auto* const cell = player.parentCell;
            const auto* const world = cell && !cell->IsInterior() ? cell->cellWorldspace : nullptr;
            return world && (hatch.worldSpaceFormId == 0u || world->GetFormID() == hatch.worldSpaceFormId);
        }

        [[nodiscard]] bool IsDeadOrInSpaceCombat(const RE::PlayerCharacter& player)
        {
            return player.IsDead() || Engine::IsPlayerInSpaceCombatSafe();
        }

        // Nobody goes through a hatch in the middle of a conversation either.
        [[nodiscard]] bool IsOnHold()
        {
            return ShipTransitionController::GetSingleton().IsInMenuOrLoading() || Engine::IsMenuOpen(Engine::Menu::kDialogue) ||
                   Engine::IsMenuOpen(Engine::Menu::kConsole);
        }

        // ---- Lids ----

        constexpr float kSecondLidDelaySec = 0.15f;

        void ShowLid(bool isInside)
        {
            auto&       lid = g_hatch->LidOn(isInside);
            auto* const hatch = lid.isShown ? nullptr : FindLoadedRef(g_hatch->HatchOn(isInside));
            if (!hatch) {
                return;  // the inside may still be loading. The lid is shown where it is by then
            }
            const auto& parts = GetHatchParts(isInside);
            const bool  slides = g_hatch->changes.PoseLid(*hatch, parts, lid.motion.Pose());
            if (isInside) {
                Engine::RaiseLadderTop(hatch, lid.motion.OpenShare());
            }
            // Not every bay's wall is thick enough to hide a whole lid.
            if (!slides || lid.motion.IsOpen()) {
                (void)g_hatch->changes.HideNode(*hatch, parts.lid, slides ? Until::kWayShut : Until::kLidsShut);
            }
            lid.isShown = !lid.motion.IsMoving();
        }

        void ShowLids()
        {
            ShowLid(false);
            ShowLid(true);
        }

        // A lid that has to rise as well takes longer, so it never waits for the other one.
        [[nodiscard]] float SecondLidDelay(const Lid& lid) noexcept
        {
            return lid.motion.Rises() ? 0.0f : kSecondLidDelaySec;
        }

        // The one on the player's side goes first.
        void OpenLids()
        {
            const bool isInside = g_hatch->isPlayerInside;
            auto&      nearLid = g_hatch->LidOn(isInside);
            auto&      farLid = g_hatch->LidOn(!isInside);
            if (nearLid.motion.IsOpening()) {
                return;
            }
            nearLid.motion.Open();
            farLid.motion.Open(SecondLidDelay(farLid));
            nearLid.isShown = farLid.isShown = false;
            // On the way down the cells change before the sound is over, and it would stay behind with the hatch.
            Engine::PlayDoorOpenSound(FindRef(g_hatch->HatchOn(isInside)), isInside ? RE::PlayerCharacter::GetSingleton() : nullptr);
        }

        // The way through is shut from here on. What fills the shaft stays out of sight until the lids have shut.
        void StartShutting(const char* reason, bool staysLoaded)
        {
            auto& hatch = *g_hatch;
            hatch.changes.ShutWay();
            hatch.isOutsideClear = hatch.isInsideClear = hatch.isRoofOpen = false;

            auto& nearLid = hatch.LidOn(hatch.isPlayerInside);
            auto& farLid = hatch.LidOn(!hatch.isPlayerInside);
            farLid.motion.Close();
            nearLid.motion.Close(SecondLidDelay(nearLid));
            nearLid.isShown = farLid.isShown = false;
            Engine::PlayDoorCloseSound(FindRef(hatch.HatchOn(hatch.isPlayerInside)));

            hatch.shutReason = reason;
            hatch.staysLoaded = staysLoaded;
            hatch.climbWhenOpen = false;
            Enter(HatchOpenState::kShutting);
        }

        // Shuts at once, and gives the inside back if it was only loaded for the hatch.
        void Shut(const char* reason, bool staysLoaded)
        {
            const std::uint32_t doorId = g_hatch->ownsInterior ? g_hatch->pair.outsideFormId : 0u;
            SnapShut(reason);
            if (doorId != 0u) {
                (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(doorId, reason, staysLoaded);
            }
        }

        // For a hatch that nobody is climbing through.
        [[nodiscard]] const char* FindReasonToShut(const RE::PlayerCharacter& player)
        {
            if (Engine::IsPlayerInCombat(&player)) {
                return "a fight";
            }
            const auto* const nearHatch = FindRef(g_hatch->HatchOn(g_hatch->isPlayerInside));
            return nearHatch && Engine::IsDoorBarred(*nearHatch) ? "a quest has barred it" : nullptr;
        }

        // ---- What is in the way ----

        void HidePlates(RE::TESObjectREFR& hatch, const HatchParts& parts)
        {
            for (const auto plate : parts.plates) {
                if (!plate.empty()) {
                    (void)g_hatch->changes.HideNode(hatch, plate, Until::kLidsShut);
                }
            }
        }

        void ClearOutsideHatch()
        {
            auto* const hatch = g_hatch->isOutsideClear ? nullptr : FindLoadedRef(g_hatch->pair.outsideFormId);
            if (hatch) {
                HidePlates(*hatch, kOutsideHatchParts);
                g_hatch->isOutsideClear = g_hatch->changes.MoveLidAside(*hatch, kOutsideHatchParts.collision);
            }
        }

        void ClearInsideHatch(const RE::PlayerCharacter& player)
        {
            auto* const hatch = FindLoadedRef(g_hatch->pair.insideFormId);
            if (!hatch) {
                return;
            }
            auto&      changes = g_hatch->changes;
            const auto collision = kInsideHatchParts.collision;
            if (g_hatch->isInsideClear) {
                (void)changes.KeepLidForOthers(*hatch, collision, player);
                return;
            }
            changes.AddParts(*hatch, g_hatch->shaft.height);
            Engine::RaiseLadderTop(hatch, g_hatch->insideLid.motion.OpenShare());
            HidePlates(*hatch, kInsideHatchParts);
            if (g_hatch->state == HatchOpenState::kOpening) {
                return;  // the player may be standing on the lid
            }
            g_hatch->isInsideClear = changes.KeepLidForOthers(*hatch, collision, player) || changes.MoveLidAside(*hatch, collision);
        }

        // Around the shaft the ship's outer models have no hole.
        void ClearBay()
        {
            constexpr float kPlugMeters = 0.55f;  // to the side of the hatch
            constexpr float kPlugBelowTopMeters = 0.50f;
            constexpr float kPlugToleranceMeters = 0.45f;
            constexpr float kHullMeters = 7.5f;
            constexpr float kRoomMeters = 12.0f;
            constexpr float kUpOrDownMeters = 3.5f;

            const auto        ship = g_hatch->isBayClear ? nullptr : Engine::ResolveLinkedDoor(g_hatch->shipHandle);
            const auto* const hatch = ship ? FindRef(g_hatch->pair.outsideFormId) : nullptr;
            if (!hatch || !hatch->parentCell) {
                return;
            }
            g_hatch->isBayClear = true;
#ifdef OSF_SHIP_PROFILE
            const Bench::Scope bayTime{ Bench::Kind::kClearBay };
#endif
            g_hatch->hulls.clear();

            struct FoundHull
            {
                RE::NiPointer<RE::TESObjectREFR> ref;
                BayHull                          hull;
            };
            std::vector<RE::NiPointer<RE::TESObjectREFR>> plugs;
            std::vector<RE::NiPointer<RE::TESObjectREFR>> rooms;
            std::vector<FoundHull>                        hulls;
            const auto&                                   foot = g_hatch->shaft.outside;
            const float                                   topZ = foot.pos.z + g_hatch->shaft.height;

            // The game keeps the parts of a ship in one of these.
            auto* const world = hatch->parentCell->cellWorldspace;
            std::array  cells{ hatch->parentCell, ship->parentCell, world ? world->GetPersistentCell(false) : nullptr };
            std::ranges::sort(cells);
            for (auto* const cell : std::ranges::subrange(cells.begin(), std::ranges::unique(cells).begin())) {
                if (!cell || cell->IsInterior()) {
                    continue;
                }
                // A cell is locked while it lists its refs, so they are changed afterwards.
                cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                    const auto base = ref && !ref->IsDisabled() && !ref->IsDeleted() ? ref->GetBaseObject() : nullptr;
                    if (!base) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    const auto  baseId = base->GetFormID();
                    const auto  pos = ref->GetPosition();
                    const float aside = std::hypot(pos.x - foot.pos.x, pos.y - foot.pos.y);
                    if (pos.z > topZ + kUpOrDownMeters) {
                        return RE::BSContainer::ForEachResult::kContinue;
                    }
                    if (IsRoomBottomPlug(baseId)) {
                        if (aside <= kPlugMeters && std::fabs(pos.z - (topZ - kPlugBelowTopMeters)) < kPlugToleranceMeters) {
                            plugs.push_back(ref);
                        }
                    } else if (const auto hull = FindBayHull(baseId)) {
                        if (aside <= kHullMeters && pos.z >= foot.pos.z - kUpOrDownMeters) {
                            hulls.push_back({ ref, *hull });
                        }
                    } else if (IsRoomHullWithHatchLip(baseId) && aside <= kRoomMeters && pos.z >= topZ) {
                        rooms.push_back(ref);  // those beside the bay stand lower
                    }
                    return RE::BSContainer::ForEachResult::kContinue;
                });
            }

            auto& changes = g_hatch->changes;
            for (const auto& plug : plugs) {
                changes.HideRef(*plug);
            }
            for (const auto& [ref, hull] : hulls) {
                g_hatch->hulls.push_back({ ref->GetFormID(), hull.collision });
                for (const auto part : hull.roof) {
                    (void)changes.HideNode(*ref, part, Until::kLidsShut);
                }
            }
            const RE::NiPoint3 roomOffset{ foot.ahead.x * kRoomHullTowardsLadderMeters + foot.right.x * kRoomHullSidewaysMeters,
                foot.ahead.y * kRoomHullTowardsLadderMeters + foot.right.y * kRoomHullSidewaysMeters, 0.0f };
            for (const auto& room : rooms) {
                (void)changes.MoveHull(*room, roomOffset);
            }
            REX::DEBUG("[Ladder] Cleared the shaft: plugs={} hulls={} rooms={}", plugs.size(), hulls.size(), rooms.size());
        }

        void SetRoofOpen(bool isOpen)
        {
            if (isOpen == g_hatch->isRoofOpen) {
                return;
            }
            if (!isOpen) {
                g_hatch->changes.Restore(Until::kRoofPassed);
                g_hatch->isRoofOpen = false;
                return;
            }
            for (const auto& [formId, collision] : g_hatch->hulls) {
                auto* const hull = FindLoadedRef(formId);
                if (hull && g_hatch->changes.SuppressCollision(*hull, collision, Until::kRoofPassed)) {
                    g_hatch->isRoofOpen = true;
                }
            }
        }

        // The game holds a climber closer to the ladder than its collision would let them.
        void ClearLadder(const Vec3& pos)
        {
            if (!LadderClimb::IsUnderWay()) {
                if (g_hatch->isPlayerInside || IsClearOfLadder(g_hatch->shaft, pos, false)) {
                    g_hatch->changes.Restore(Until::kOffLadder);
                }
            } else if (auto* const hatch = FindLoadedRef(g_hatch->pair.outsideFormId)) {
                (void)g_hatch->changes.SuppressCollision(*hatch, kOutsideHatchParts.collision, Until::kOffLadder);
            }
        }

        void ClearTheWay(const RE::PlayerCharacter& player, const Vec3& pos)
        {
#ifdef OSF_SHIP_PROFILE
            const Bench::Scope clearTime{ Bench::Kind::kClearWay };
#endif
            ClearLadder(pos);
            ClearOutsideHatch();
            ClearInsideHatch(player);
            ClearBay();
        }

        // ---- The way through ----

        void StepAside(RE::PlayerCharacter& player)
        {
            const auto& landing = g_hatch->shaft.End(IsInside(g_hatch->pair, player)).landing;
            (void)Engine::SetActorPosition(&player, ToNiPoint3(landing));
        }

        // Has the game change the cells. That happens in one of the next frames.
        void Cross(RE::PlayerCharacter& player, ShipTransitionController::BayCrossing crossing, bool toInside, const Vec3& target)
        {
            auto* const hatch = FindRef(g_hatch->HatchOn(!toInside));
            crossing.isBoard = toInside;
            crossing.doorAFormId = g_hatch->HatchOn(!toInside);
            crossing.shipHandle = g_hatch->shipHandle;
            crossing.shipFormId = g_hatch->shipFormId;
            crossing.target = target;
            crossing.hatchLanding = g_hatch->shaft.End(toInside).landing;
            SetCrossing(true);
            if (!hatch || !ShipTransitionController::GetSingleton().GoThroughHatch(crossing, *hatch, player)) {
                REX::WARN("[Ladder] The game would not take the player {} through hatch 0x{:08X}", toInside ? "in" : "out", crossing.doorAFormId);
                OnCrossingAbandoned();
            }
        }

        // To the same place of the shaft on the other side. The player keeps moving and looking the way they do.
        // fallStartZ: somebody in the air stays there, and fell from this height on that side.
        void CarryOn(RE::PlayerCharacter& player, bool toInside, const Vec3& target, std::optional<float> fallStartZ = std::nullopt)
        {
            const auto frame = BuildHatchFrame(g_hatch->shaft, toInside);
            auto       crossing = ShipTransitionController::StartCrossing(player, player.GetPosition(), frame);
            crossing.velocity = RotateVelocityXY(Engine::GetActorVelocity(player).value_or(Vec3{}), frame.deltaYawRad);
            crossing.fallStartZ = fallStartZ;
            Cross(player, crossing, toInside, target);
        }

        // To the spot where the game itself puts whoever uses the hatch.
        void GoStraightIn(RE::PlayerCharacter& player)
        {
            auto crossing = ShipTransitionController::StartCrossing(player, player.GetPosition(), BuildHatchFrame(g_hatch->shaft, true));
            crossing.velocity = {};
            crossing.camSnap = {};
            Cross(player, crossing, true, g_hatch->shaft.inside.landing);
        }

        // The whole climb is outside, so the way down starts with a change of cells. They stay where they are if they can.
        void StepOut(RE::PlayerCharacter& player)
        {
            const auto& shaft = g_hatch->shaft;
            const Vec3  outside = CarryAcrossShaft(shaft, ToVec3(player.GetPosition()), false);
            const Vec3  top = ComputeTopStart(shaft.outside.pos, shaft.outside.yaw, ComputeLadderHeight(shaft.height), outside);
            SetRoofOpen(true);
            LadderClimb::Request(g_hatch->pair.outsideFormId, BuildBayLadder(shaft.height));
            CarryOn(player, false, top);
        }

        // Opens both lids, and starts the climb right away when asked. Upwards, the climb takes longer than the lids do.
        void StartHatch(bool climb)
        {
            auto& hatch = *g_hatch;
            OpenLids();
            hatch.airlockWatch = {};
            hatch.climbWhenOpen = climb;
            if (hatch.isPlayerInside) {
                Enter(HatchOpenState::kOpening);
            } else {
                Enter(HatchOpenState::kOpen);
                if (climb) {
                    LadderClimb::Request(hatch.pair.outsideFormId, BuildBayLadder(hatch.shaft.height));
                }
            }
        }

        // While the player is outside. True for as long as the game's climb has them, or is about to.
        bool ServeClimb(RE::PlayerCharacter& player, const Vec3& pos)
        {
            constexpr float kAtTopMeters = 0.5f;
            constexpr float kAboveFloorMeters = 0.06f;
            const auto&     shaft = g_hatch->shaft;
            const float     up = MetersAboveFoot(shaft, pos, false);
            const bool      isAtTop = up >= shaft.height - kAtTopMeters;
            switch (LadderClimb::Advance(player)) {
            case LadderClimb::Progress::kNone:
                return false;
            case LadderClimb::Progress::kWaiting:
                if (isAtTop) {
                    // There is nothing under them yet, and the game starts no climb from half a meter too low.
                    (void)Engine::SetActorVelocity(player, Vec3{});
                }
                return true;
            case LadderClimb::Progress::kUnderWay:
                SetRoofOpen(IsUpInShaft(up, g_hatch->isRoofOpen));
                return true;
            case LadderClimb::Progress::kEnded:
                if (isAtTop) {
                    // They stand in the air, right where the floor is inside the ship.
                    Vec3 inside = CarryAcrossShaft(shaft, pos, true);
                    inside.z = std::max(inside.z, shaft.inside.pos.z + kAboveFloorMeters);
                    CarryOn(player, true, inside);
                    return true;
                }
                g_hatch->hasLetGo = true;
                return false;
            case LadderClimb::Progress::kRefused:
                if (isAtTop) {
                    SetRoofOpen(false);
                    StepAside(player);
                } else {
                    GoStraightIn(player);
                }
                return true;
            }
            return false;
        }

        // Somebody can also jump, boost or fall through the open hatch.
        bool ServeFreeWay(RE::PlayerCharacter& player, const Vec3& pos)
        {
            constexpr float kBoostMps = 1.0f;  // faster than any climb
            constexpr float kNextCrossingSec = 0.45f;
            auto&           hatch = *g_hatch;
            const float     speedUp = Engine::GetActorVelocity(player).value_or(Vec3{}).z;
            SetRoofOpen(IsPassingBayRoof(hatch.shaft, pos, hatch.isPlayerInside, speedUp, hatch.isRoofOpen));

            // Whoever lets go of the ladder falls back into the bay, unless they boost up.
            const auto target = FindFreeCrossing(hatch.shaft, pos, hatch.isPlayerInside);
            hatch.hasLetGo = hatch.hasLetGo && target && speedUp < kBoostMps;
            if (!target || hatch.hasLetGo || hatch.sinceCrossingSec < kNextCrossingSec) {
                return false;
            }
            SetRoofOpen(true);
            const auto fallStartZ = Engine::GetFallStartZ(player).transform([&](float z) {
                return CarryAcrossShaft(hatch.shaft, { pos.x, pos.y, z }, !hatch.isPlayerInside).z;
            });
            if (!fallStartZ) {
                REX::DEBUG("[Ladder] The game has no height that the player fell from, so their fall starts over");
            }
            CarryOn(player, !hatch.isPlayerInside, *target, fallStartZ);
            return true;
        }

        // ---- E on the hatch ----

        [[nodiscard]] std::optional<OpenHatch> Inspect(
            const Engine::DoorInfo& info, const ShipSubSceneManager::ShipWalkThroughContext& way, const RE::PlayerCharacter& player)
        {
            const auto ship = Engine::ResolveLinkedDoor(way.shipHandle);
            const auto pair = ship ? Engine::InspectHatchPair(info, *ship) : std::nullopt;
            const auto shaft = pair ? BuildHatchShaft(pair->outside, pair->inside, ship->GetPosition().z) : std::nullopt;
            auto*      outside = pair ? FindRef(pair->outsideFormId) : nullptr;
            if (!shaft || !outside || !LadderClimb::IsUpright(*outside)) {
                return std::nullopt;
            }
            OpenHatch hatch{};
            hatch.pair = *pair;
            hatch.shaft = *shaft;
            hatch.outsideLid.motion = HatchLidMotion{ FindShaftModel(shaft->height).value_or(ShaftModel{}).lidRiseMeters };
            hatch.shipHandle = way.shipHandle;
            hatch.shipFormId = way.shipFormId;
            hatch.worldSpaceFormId = way.resolvedWs ? way.resolvedWs->GetFormID() : pair->worldSpaceFormId;
            hatch.isPlayerInside = IsInside(*pair, player);
            hatch.ownsInterior = way.isBoard;
            hatch.lastFrameMs = Engine::NowMs();
            return hatch;
        }

        // Raises the ramp first where the bay is an airlock.
        [[nodiscard]] bool StartAirlock(const OpenHatch& hatch)
        {
            auto* const outside = FindRef(hatch.pair.outsideFormId);
            if (!ConfigManager::GetSingleton().Get().ship.bayAirlock || !outside) {
                return false;
            }
            const auto ramp = BayAirlock::FindUsableRamp(
                *outside, Engine::ResolveLinkedDoor(hatch.shipHandle).get(), !hatch.isPlayerInside);
            if (!ramp) {
                return false;
            }
            BayAirlock::Start({ .doorId = hatch.HatchOn(hatch.isPlayerInside),
                                  .otherDoorId = hatch.HatchOn(!hatch.isPlayerInside),
                                  .shipId = hatch.shipFormId,
                                  .shipCellId = hatch.pair.insideCellFormId,
                                  .isBoarding = !hatch.isPlayerInside },
                *ramp);
            return true;
        }

        enum class Airlock
        {
            kStart,
            kReady
        };

        // Also true when the hatch opens later, for the ramp or the ship.
        [[nodiscard]] bool Open(RE::TESObjectREFR& door, RE::PlayerCharacter& player, Airlock airlock)
        {
            constexpr float kFarthestClimbMeters = 2.6f;
            Engine::DoorInfo info{};
            if (!Engine::InspectDoor(&door, info)) {
                return false;
            }
            auto&      ships = ShipSubSceneManager::GetSingleton();
            const auto way = ships.EvaluateWalkThroughForDoor(info, &player);
            if (!way.eligible) {
                if (way.rejectReason != ShipWalkThroughRejectReason::kDisabledByConfig) {
                    REX::INFO("[Ladder] No climb at hatch 0x{:08X}: {}", info.doorFormId, ToString(way.rejectReason));
                }
                return false;
            }
            constexpr auto kReason = "a hatch opens";
            ShipTransitionController::GetSingleton().ShutOpenDoorsAtOnce(kReason);
            if (way.isBoard && !ships.PromoteOrPreMountForBayHold(way.shipHandle, way.shipFormId, info.destCell)) {
                return false;
            }
            auto hatch = Inspect(info, way, player);
            if (!hatch) {
                REX::INFO("[Ladder] No climb at hatch 0x{:08X}: it has no upright shaft to another one", info.doorFormId);
                if (way.isBoard) {
                    (void)ships.DemoteToApproachOrDetach(info.doorFormId, "no ladder shaft", true);
                }
                return false;
            }
            if (airlock == Airlock::kStart) {
                if (StartAirlock(*hatch)) {
                    return true;
                }
                BayAirlock::Abort(kReason);
                if (way.isBoard &&
                    ShipTransitionController::GetSingleton().WaitForShip(info.doorFormId, hatch->pair.insideCellFormId)) {
                    return true;
                }
            }
            g_isCellGone.store(false);
            g_hatch = std::move(hatch);
            const bool autoClimb = ConfigManager::GetSingleton().Get().ship.ladderHatchAutoClimb;
            REX::DEBUG("[Ladder] Hatch OPEN from={} outside=0x{:08X} inside=0x{:08X} ship=0x{:08X} height={:.2f} autoClimb={}",
                g_hatch->isPlayerInside ? "inside" : "outside", g_hatch->pair.outsideFormId, g_hatch->pair.insideFormId,
                g_hatch->shipFormId, g_hatch->shaft.height, autoClimb);
            // They may have stepped back while the ramp came up, and a climb must not pull them in from there. On the way down
            // that is checked once the lid is open.
            const float metersAway = MetersFromHatch(g_hatch->shaft, ToVec3(player.GetPosition()), g_hatch->isPlayerInside);
            StartHatch(autoClimb && (g_hatch->isPlayerInside || metersAway <= kFarthestClimbMeters));
            return true;
        }

        [[nodiscard]] bool UseAgain(RE::PlayerCharacter& player, bool isClimbSkipped)
        {
            auto& hatch = *g_hatch;
            if (hatch.isCrossing || LadderClimb::IsRequested() || LadderClimb::IsUnderWay()) {
                return true;
            }
            if (const char* const reason = IsDeadOrInSpaceCombat(player) ? "dead or in space combat" : FindReasonToShut(player)) {
                Shut(reason, false);
                return false;
            }
            if (isClimbSkipped) {
                Shut("climb skipped", true);
                return false;
            }
            if (hatch.state == HatchOpenState::kOpening) {
                hatch.climbWhenOpen = true;
                return true;
            }
            const bool climb = hatch.state == HatchOpenState::kOpen || ConfigManager::GetSingleton().Get().ship.ladderHatchAutoClimb;
            hatch.isPlayerInside = IsInside(hatch.pair, player);
            if (!hatch.isPlayerInside) {
                auto* const inside = RE::TESForm::LookupByID<RE::TESObjectCELL>(hatch.pair.insideCellFormId);
                if (!ShipSubSceneManager::GetSingleton().PromoteOrPreMountForBayHold(hatch.shipHandle, hatch.shipFormId, inside)) {
                    Shut("the inside would not load", false);
                    return false;
                }
                hatch.ownsInterior = true;
            }
            StartHatch(climb);
            return true;
        }

        // ---- Prompt ----

        // Works out where on the screen a prompt goes. Behind the camera, where the depth (z) is not above 0, there is none.
        struct PromptToScreen
        {
            static bool Modified(const RE::NiPoint3* position, RE::NiPoint3* screen, bool keepOnScreen)
            {
                const bool isOffScreen = Original(position, screen, keepOnScreen);
                if (screen->z > 0.0f) {
                    return isOffScreen;
                }
                const auto view = GetView();
                const auto spot = view && view->IsReady() ? FindLadderPromptSpot(view->shaft, ToVec3(*position)) : std::nullopt;
                if (!spot) {
                    return isOffScreen;
                }
                const auto onLadder = ToNiPoint3(*spot);
                return Original(&onLadder, screen, keepOnScreen);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::Prompt_PlaceOnScreen), Engine::Offsets::kPlacePromptToScreenCall, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<PromptToScreen>();
    }

    std::optional<LookedAtHatch> LookAtOpenHatch(
        const RE::PlayerCharacter& player, const RE::NiPoint3& viewPos, const RE::NiPoint3& viewDir)
    {
        const auto view = GetView();
        if (!view || !view->IsReady()) {
            return std::nullopt;
        }
        const bool isInside = IsInside(view->pair, player);
        return LookedAtHatch{
            .handle = isInside ? view->pair.insideHandle : view->pair.outsideHandle,
            .otherSide = isInside ? view->pair.outsideHandle : view->pair.insideHandle,
            .hasPrompt = IsLookingAtLadder(view->shaft, ToVec3(player.GetPosition()), isInside, ToVec3(viewPos), ToVec3(viewDir))
        };
    }

    HatchOpenState StateOf(std::uint32_t doorId)
    {
        const auto view = GetView();
        return view && (doorId == view->pair.outsideFormId || doorId == view->pair.insideFormId) ?
            view->state : HatchOpenState::kClosed;
    }

    bool Holds(std::uint32_t doorId)
    {
        return StateOf(doorId) != HatchOpenState::kClosed;
    }

    // Others do not climb. The game puts them on its own spot on the other side, which must not be over the open hole.
    // Companions wait until the player is off the ladder, and CompanionArrival brings them.
    bool CanOthersPass(std::uint32_t doorId, const RE::TESObjectREFR& other)
    {
        const auto        view = GetView();
        const auto* const actor = other.As<RE::Actor>();
        return view && actor && !Engine::IsCompanion(*actor) &&
               (doorId == view->pair.insideFormId || view->pair.isInsideLandingClear);
    }

    bool TryUse(RE::TESObjectREFR& door, RE::PlayerCharacter& player)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope hatchUse{ Bench::Kind::kUseHatch };
#endif
        const auto base = door.GetBaseObject();
        const auto baseId = base ? base->GetFormID() : 0u;
        if (!player.parentCell || !IsLandingHatch(baseId)) {
            return false;
        }
        DropIfForgotten();
        if (g_hatch && !Holds(door.GetFormID())) {
            Shut("another hatch is used", false);
        }
        const bool isClimbSkipped = HatchPrompt::IsClimbSkipped(door.GetFormID());
        if (g_hatch) {
            return UseAgain(player, isClimbSkipped);
        }
        if (isClimbSkipped) {
            return false;
        }
        return BayAirlock::IsRampRising(door.GetFormID()) ||
               ShipTransitionController::GetSingleton().IsWaitingForShip(door.GetFormID()) || Open(door, player, Airlock::kStart);
    }

    bool OpenInAirlock(RE::TESObjectREFR& door, RE::PlayerCharacter& player)
    {
        DropIfForgotten();
        return !g_hatch && Open(door, player, Airlock::kReady);
    }

    void TurnBack(RE::PlayerCharacter& player)
    {
        DropIfForgotten();
        if (!g_hatch || g_hatch->state != HatchOpenState::kOpen || IsPlayerOnTheWay()) {
            return;
        }
        // The ladder turns solid at once, and so does the lid in the floor inside.
        const bool isInside = IsInside(g_hatch->pair, player);
        const auto pos = ToVec3(player.GetPosition());
        if (!IsClearOfLadder(g_hatch->shaft, pos, isInside) || (isInside && IsInHatchsWay(g_hatch->shaft, pos, true))) {
            StepAside(player);
        }
        StartShutting("the player turns back", true);
    }

    void OnFrame(double nowMs)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope hatchTime{ Bench::Kind::kHatch };
#endif
        constexpr double kLongestFrameSec = 0.1;
        constexpr float  kLidClearOfFeetMeters = 1.03f;
        constexpr float  kFeetReachLidSec = 0.27f;
        constexpr float  kWalkedAwayMeters = 3.5f;

        if (g_hatch && Engine::IsWorldGoingAway()) {
            Forget();
        }
        DropIfForgotten();
        if (!g_hatch || g_hatch->isCrossing) {
            return;  // the game can run this in the middle of a change of cells
        }
        auto&       hatch = *g_hatch;
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (g_isCellGone.exchange(false) || !player || (!IsInside(hatch.pair, *player) && !IsOutside(hatch, *player))) {
            Shut("the player or a cell is gone", false);
            return;
        }
        // A seamless takeoff can leave the player in the same cell. Stop before a pending
        // climb can move them or ask for the third-person camera.
        if (!Engine::IsShipStillLanded(hatch.shipFormId)) {
            Shut("the ship takes off", false);
            return;
        }
        hatch.isPlayerInside = IsInside(hatch.pair, *player);
        const auto pos = ToVec3(player->GetPosition());
        if (hatch.state != HatchOpenState::kShutting) {
            ClearTheWay(*player, pos);
        }
        if (IsDeadOrInSpaceCombat(*player)) {
            Shut("dead or in space combat", false);
            return;
        }
        if (hatch.state == HatchOpenState::kOpen && !IsPlayerOnTheWay()) {
            if (const char* const reason = FindReasonToShut(*player)) {
                StartShutting(reason, false);
                return;
            }
        }

        const double elapsedSec = std::clamp((nowMs - std::exchange(hatch.lastFrameMs, nowMs)) / 1000.0, 0.0, kLongestFrameSec);
        if (IsOnHold()) {
            return;
        }
        const auto passedSec = static_cast<float>(elapsedSec);
        hatch.sinceCrossingSec += passedSec;
        hatch.outsideLid.motion.Advance(passedSec);
        hatch.insideLid.motion.Advance(passedSec);
        ShowLids();

        if (hatch.state == HatchOpenState::kShutting) {
            if (hatch.outsideLid.motion.IsClosed() && hatch.insideLid.motion.IsClosed()) {
                Shut(hatch.shutReason, hatch.staysLoaded);
            }
            return;
        }
        if (hatch.state == HatchOpenState::kOpening) {
            const float leadSec = hatch.climbWhenOpen ? kFeetReachLidSec : 0.0f;
            if (hatch.insideLid.motion.WillBeOpenBy(kLidClearOfFeetMeters, leadSec)) {
                const bool shouldClimb = std::exchange(hatch.climbWhenOpen, false);
                Enter(HatchOpenState::kOpen);
                if (shouldClimb && MetersFromHatch(hatch.shaft, pos, true) <= kWalkedAwayMeters) {
                    StepOut(*player);
                }
            }
            return;
        }

        if ((!hatch.isPlayerInside && ServeClimb(*player, pos)) || ServeFreeWay(*player, pos)) {
            return;
        }
        const bool isClear = !IsInHatchsWay(hatch.shaft, pos, hatch.isPlayerInside) &&
                             IsClearOfLadder(hatch.shaft, pos, hatch.isPlayerInside);
        // Only an airlock is too small to walk away from its hatch, so only there does stepping back count.
        const bool  isInAirlock = BayAirlock::IsSealed();
        const float metersAway = isInAirlock ? MetersFromHatch(hatch.shaft, pos, hatch.isPlayerInside) : 0.0f;
        const bool  isDone = (isInAirlock || ConfigManager::GetSingleton().Get().ship.performanceMode) &&
                            hatch.airlockWatch.ShouldShut(isClear, metersAway, elapsedSec * 1000.0);
        if (!hatch.isRoofOpen && (isDone || ShouldShutHatch(hatch.shaft, pos, hatch.isPlayerInside))) {
            StartShutting("the player has left it", true);
        }
    }

    bool IsOpen()
    {
        return g_hatch && !g_isForgotten.load();
    }

    bool IsPlayerOnTheWay()
    {
        const auto* const player = RE::PlayerCharacter::GetSingleton();
        return IsOpen() && player &&
               (g_hatch->isCrossing || LadderClimb::IsRequested() || LadderClimb::IsUnderWay() ||
                   IsInShaft(g_hatch->shaft, ToVec3(player->GetPosition()), IsInside(g_hatch->pair, *player)));
    }

    bool OnCrossed(const RE::PlayerCharacter& player, float speedUp, bool isInsideKept)
    {
        DropIfForgotten();
        if (!g_hatch) {
            return false;
        }
        auto& hatch = *g_hatch;
        hatch.isPlayerInside = IsInside(hatch.pair, player);
        hatch.ownsInterior = isInsideKept;
        hatch.sinceCrossingSec = 0.0f;
        hatch.airlockWatch.OnCrossed();
        hatch.lastFrameMs = Engine::NowMs();
        SetCrossing(false);
        // The game may have loaded a model anew in the meantime.
        const auto pos = ToVec3(player.GetPosition());
        hatch.isOutsideClear = hatch.isInsideClear = hatch.isBayClear = false;
        hatch.outsideLid.isShown = hatch.insideLid.isShown = false;
        ClearTheWay(player, pos);
        // Whoever is about to climb down stands beside the shaft, in the middle of the hull.
        if (!LadderClimb::IsRequested() && !IsPassingBayRoof(hatch.shaft, pos, hatch.isPlayerInside, speedUp, hatch.isRoofOpen)) {
            SetRoofOpen(false);
        }
        ShowLids();  // before the first picture on this side
        REX::DEBUG("[Ladder] Hatch CROSSED to={} pos=({:.2f},{:.2f},{:.2f}) speedUp={:.2f} insideKept={}",
            hatch.isPlayerInside ? "inside" : "outside", pos.x, pos.y, pos.z, speedUp, hatch.ownsInterior);
        return true;
    }

    void OnCrossingAbandoned()
    {
        DropIfForgotten();
        LadderClimb::DropRequest();
        if (g_hatch) {
            SetCrossing(false);
            if (auto* const player = RE::PlayerCharacter::GetSingleton()) {
                StepAside(*player);
            }
        }
    }

    void SnapShut(const char* reason)
    {
        DropIfForgotten();
        if (!g_hatch) {
            return;
        }
        LadderClimb::Stop();
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (player && !player->IsDead() &&
            (g_hatch->isCrossing || IsInShaft(g_hatch->shaft, ToVec3(player->GetPosition()), IsInside(g_hatch->pair, *player)))) {
            StepAside(*player);
        }
        g_hatch->changes.RestoreAll();
        g_hatch.reset();
        ShareView();
        REX::DEBUG("[Ladder] Hatch SHUT reason='{}'", reason);
    }

    void OnCellEvict(std::uint32_t cellFormId)
    {
        const auto view = GetView();
        if (view && (cellFormId == view->pair.outsideCellFormId || cellFormId == view->pair.insideCellFormId)) {
            g_isCellGone.store(true);
        }
    }

    void Forget()
    {
        g_isForgotten.store(true);
        std::scoped_lock lock{ g_viewMutex };
        g_view.reset();
    }
}
