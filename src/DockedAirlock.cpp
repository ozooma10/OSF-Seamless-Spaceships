#include "DockedAirlock.h"

#include "AirlockRooms.h"
#include "Config.h"
#include "DockedCrossing.h"
#include "EngineBindings.h"
#include "ShipPolicy.h"
#include "ShipTransitionController.h"
#include "TransitionCellRefDeferral.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <limits>
#include <mutex>
#include <optional>
#include <ranges>
#include <thread>
#include <utility>
#include <vector>

namespace OSF::Seamless::DockedAirlock
{
    namespace
    {
        constexpr std::array kSides{ AirlockSide::kShip, AirlockSide::kStation };

        struct Vessel
        {
            std::uint32_t    shipId{ 0 };
            std::uint32_t    cellId{ 0 };
            std::uint32_t    dockingDoorId{ 0 };
            DockingDoorPlace door{};
            AirlockFrame     room{};  // only once there is a deck for it
        };
        using Berth = std::array<Vessel, 2>;  // by AirlockSide

        // Where the rooms go while the ship stays docked. There is none until both vessels have room for one.
        std::mutex           g_berthMutex;
        std::optional<Berth> g_berth;

        // Some part may be somewhere else than in its holding cell. A save that has just loaded can have them anywhere.
        std::atomic<bool>   g_isOut{ true };
        std::atomic<bool>   g_isPuttingAway{ false };
        std::atomic<bool>   g_isSaving{ false };
        std::atomic<bool>   g_isBerthOutdated{ false };
        std::atomic<bool>   g_isPluginOutdated{ false };
        std::atomic<double> g_noRoomsUntilMs{ 0.0 };
        bool                g_areHooksInstalled{ false };  // once the game has loaded the mod

        // From here on only the thread that runs the game's tasks
        struct Search
        {
            std::uint32_t                       homeId{ 0 };
            std::uint32_t                       partnerId{ 0 };
            std::optional<Berth>                berth;  // still without rooms
            std::array<BerthSurvey, 2>          surveys{};
            std::array<std::optional<float>, 2> decks{};
            double                              nextLookMs{ 0.0 };
        };
        Search g_search;
        double g_nextTickMs{ 0.0 };
        double g_nextLoadMs{ 0.0 };
        bool   g_wasOutForSave{ false };

        std::atomic<AirlockSide> g_cameFrom{ AirlockSide::kShip };  // the vessel that the player has last been in

        struct WaitingDoor
        {
            std::uint32_t doorId;
            double        pressedMs;
            double        loadingMs;  // when what is behind it was last seen loading
        };
        std::mutex                 g_waitingMutex;
        std::optional<WaitingDoor> g_waitingDoor;

        [[nodiscard]] std::optional<Berth> GetBerth()
        {
            std::scoped_lock lock{ g_berthMutex };
            return g_berth;
        }

        void SetBerth(const std::optional<Berth>& berth)
        {
            std::scoped_lock lock{ g_berthMutex };
            g_berth = berth;
        }

        void StopWaiting()
        {
            std::scoped_lock lock{ g_waitingMutex };
            g_waitingDoor.reset();
        }

        void KeepWaiting(const WaitingDoor& waiting)
        {
            std::scoped_lock lock{ g_waitingMutex };
            if (g_waitingDoor && g_waitingDoor->doorId == waiting.doorId) {
                g_waitingDoor = waiting;
            }
        }

        [[nodiscard]] bool IsChosen()
        {
            const auto config = ConfigManager::GetSingleton().Get();
            return IsDockedAirlockEnabled(config.enabled, config.ship);
        }

        [[nodiscard]] RE::TESObjectCELL* FindCell(const Vessel& vessel)
        {
            return RE::TESForm::LookupByID<RE::TESObjectCELL>(vessel.cellId);
        }

        [[nodiscard]] bool IsLoaded(const RE::TESObjectCELL* cell)
        {
            return Engine::CellHasMountedSubScene(cell) && Engine::IsCellFullyLoaded(cell);
        }

        // If it is neither loaded nor unloaded, it is on the way from one to the other.
        [[nodiscard]] bool IsUnloaded(const RE::TESObjectCELL* cell)
        {
            return !cell || (cell->cellState == RE::TESObjectCELL::CELL_STATE::kNotLoaded && cell->unk120 == 0u);
        }

        // Whether the game can put the player into the vessel's room.
        [[nodiscard]] bool IsReady(const Vessel& vessel)
        {
            const auto* const cell = FindCell(vessel);
            return IsLoaded(cell) && AirlockRooms::IsLoadedAt(vessel.room, *cell);
        }

        [[nodiscard]] bool IsInRoom(const Vessel& vessel, const RE::Actor& actor, float marginMeters = 0.0f)
        {
            return actor.parentCell && actor.parentCell->GetFormID() == vessel.cellId &&
                   vessel.room.Holds(ToVec3(actor.GetPosition()), marginMeters);
        }

        [[nodiscard]] bool IsBarred(const Vessel& vessel)
        {
            const auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(vessel.dockingDoorId);
            return !door || Engine::IsDoorBarred(*door);
        }

        // The ship is still docked, and nothing has barred either docking door since.
        [[nodiscard]] bool IsOpenBetween(const Berth& berth, RE::PlayerCharacter& player)
        {
            const auto        home = Engine::GetPlayerHomeShipSafe(&player);
            const auto* const partner = home ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
            return partner && home->GetFormID() == berth[0].shipId && partner->GetFormID() == berth[1].shipId &&
                   std::ranges::none_of(berth, IsBarred);
        }

        // The two docking doors that lead to each other, if the game has made them so and each vessel has the right one.
        struct DockingDoors
        {
            RE::NiPointer<RE::TESObjectREFR> here;
            RE::NiPointer<RE::TESObjectREFR> there;
        };

        [[nodiscard]] const DockingDoorSpec* FindSpec(const RE::TESObjectREFR& door)
        {
            const auto base = !door.IsDisabled() && !door.IsDeleted() ? door.GetBaseObject() : nullptr;
            return base ? FindDockingDoor(base->GetFormID()) : nullptr;
        }

        [[nodiscard]] RE::NiPointer<RE::TESObjectREFR> FindOtherDoor(RE::TESObjectREFR& door)
        {
            constexpr float  kLevelRadians = 0.01f;
            Engine::DoorInfo info{};
            if (!Engine::InspectDoor(&door, info) || info.transitionCell || info.sourceCellKind != InteriorCellKind::kSpaceshipInterior ||
                info.destCellKind != InteriorCellKind::kSpaceshipInterior || std::fabs(info.doorRot.x) > kLevelRadians ||
                std::fabs(info.doorRot.y) > kLevelRadians) {
                return nullptr;
            }
            auto other = Engine::ResolveLinkedDoor(info.linkedDoorHandle);
            return other && other->parentCell == info.destCell && FindSpec(*other) ? other : nullptr;
        }

        [[nodiscard]] std::optional<DockingDoors> FindDockingDoors(const RE::TESObjectCELL& cell, const RE::TESObjectREFR& otherShip)
        {
            // A cell is locked while it lists its refs, so the other side is looked up afterwards.
            std::vector<RE::NiPointer<RE::TESObjectREFR>> doors;
            cell.ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                if (FindSpec(*ref)) {
                    doors.push_back(ref);
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });

            std::optional<DockingDoors> found;
            for (const auto& door : doors) {
                const auto other = FindOtherDoor(*door);
                if (!other || Engine::GetShipOfCell(other->parentCell).get() != &otherShip || FindOtherDoor(*other) != door) {
                    continue;
                }
                if (found) {
                    return std::nullopt;  // no telling which of them the player will take
                }
                found = DockingDoors{ door, other };
            }
            return found;
        }

        [[nodiscard]] Vessel MakeVessel(const RE::TESObjectREFR& ship, const RE::TESObjectREFR& door)
        {
            return {
                .shipId = ship.GetFormID(),
                .cellId = door.parentCell->GetFormID(),
                .dockingDoorId = door.GetFormID(),
                .door = { .pos = ToVec3(door.GetPosition()), .yaw = door.GetAngle().z, .metersToOuterDoor = FindSpec(door)->metersToOuterDoor },
            };
        }

        [[nodiscard]] std::optional<Berth> FindBerth(const RE::PlayerCharacter& player, const RE::TESObjectREFR& home, RE::TESObjectREFR& partner)
        {
            if (!Engine::IsStarstation(partner)) {
                return std::nullopt;
            }
            const auto from = Engine::GetShipOfCell(player.parentCell);
            const bool isAtHome = from.get() == &home;
            if (!isAtHome && from.get() != &partner) {
                return std::nullopt;
            }
            const auto doors = FindDockingDoors(*player.parentCell, isAtHome ? partner : home);
            if (!doors) {
                return std::nullopt;
            }
            const Berth berth{ MakeVessel(home, isAtHome ? *doors->here : *doors->there), MakeVessel(partner, isAtHome ? *doors->there : *doors->here) };
            // The Key never loads ahead, so the airlock would only ever lead out of it.
            return DoesSceneWaitInside(berth[1].cellId) ? std::nullopt : std::optional{ berth };
        }

        [[nodiscard]] bool HasPassagewayInTheWay(const Vessel& vessel, const RE::TESObjectCELL& cell)
        {
            constexpr float     kRadiusMeters = 12.0f;  // with a ladder that starts two decks below
            const RE::NiPoint3A origin{ vessel.door.pos.x, vessel.door.pos.y, vessel.door.pos.z };
            bool                isInTheWay = false;
            cell.ForEachReferenceInRange(origin, kRadiusMeters, [&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                const auto base = !ref->IsDisabled() && !ref->IsDeleted() ? ref->GetBaseObject() : nullptr;
                if (!base || ref->GetFormID() == vessel.dockingDoorId || (!base->Is(RE::FormType::kDOOR) && !IsLadderOrHatch(base->GetFormID()))) {
                    return RE::BSContainer::ForEachResult::kContinue;
                }
                isInTheWay = IsCutOff(vessel.door, { base->GetFormID(), ToVec3(ref->GetPosition()), ToVec3(base->boundMin), ToVec3(base->boundMax) });
                return isInTheWay ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
            });
            return isInTheWay;
        }

        // Whether there is room behind the docking door, and how high the deck is there.
        [[nodiscard]] BerthSurvey::Result Survey(const Vessel& vessel, RE::TESObjectCELL& cell)
        {
            auto* const world = Engine::GetCellHavokWorldPtr(&cell);
            if (!Engine::IsValidHavokWorld(world)) {
                return std::unexpected{ BerthProblem::kNoFloor };
            }
            const auto cast = [world](const std::vector<Ray>& rays, Engine::RayTarget target) {
                std::vector<RayResult> hits;
                hits.reserve(rays.size());
                for (const auto& ray : rays) {
                    hits.push_back(Engine::CastRay(*world, ray, target));
                }
                return hits;
            };

            using enum Engine::RayTarget;
            const auto deckZ = ReadDeck(cast(AimAtDeck(vessel.door), kFloor), vessel.door.pos.z);
            if (!deckZ) {
                return deckZ;
            }
            if (const auto problem = ReadFloor(cast(AimAtFloor(vessel.door, *deckZ), kFloor), *deckZ)) {
                return std::unexpected{ *problem };
            }
            if (std::ranges::any_of(cast(AimAlongRoom(vessel.door, *deckZ), kBody), &RayResult::has_value)) {
                return std::unexpected{ BerthProblem::kBlocked };
            }
            if (HasPassagewayInTheWay(vessel, cell)) {
                return std::unexpected{ BerthProblem::kPassageway };
            }
            return deckZ;
        }

        // A little at a time: one vessel each time, and only while it is loaded anyway.
        void AdvanceSearch(const RE::PlayerCharacter& player, const RE::TESObjectREFR& home, RE::TESObjectREFR& partner, double nowMs)
        {
            constexpr double kLookAgainMs = 1000.0;
            constexpr double kTryAgainMs = 30'000.0;  // the player may have moved what was in the way

            if (nowMs < g_search.nextLookMs) {
                return;
            }
            if (!g_search.berth) {
                g_search.nextLookMs = nowMs + kLookAgainMs;
                g_search.berth = FindBerth(player, home, partner);
                if (!g_search.berth) {
                    return;
                }
            }
            for (const auto side : kSides) {
                const auto  index = std::to_underlying(side);
                const auto& vessel = (*g_search.berth)[index];
                auto* const cell = FindCell(vessel);
                if (g_search.decks[index] || !cell || !IsLoaded(cell)) {
                    continue;
                }
                const auto result = g_search.surveys[index].Add(Survey(vessel, *cell));
                if (result && *result) {
                    g_search.decks[index] = **result;
                } else if (result) {
                    REX::INFO("[DockedAirlock] No airlock at docking door 0x{:08X}: {}", vessel.dockingDoorId, ToString(result->error()));
                    g_search = { .homeId = g_search.homeId, .partnerId = g_search.partnerId, .nextLookMs = nowMs + kTryAgainMs };
                    return;
                }
                break;
            }
            if (!g_search.decks[0] || !g_search.decks[1]) {
                return;
            }
            auto& berth = *g_search.berth;
            for (const auto side : kSides) {
                auto& vessel = berth[std::to_underlying(side)];
                vessel.room = PlaceAirlock(side, vessel.door, *g_search.decks[std::to_underlying(side)]);
            }
            REX::INFO("[DockedAirlock] There is room for an airlock between docking doors 0x{:08X} and 0x{:08X}, on decks {:+.1f} and {:+.1f} mm from them",
                berth[0].dockingDoorId, berth[1].dockingDoorId, 1000.0f * (berth[0].room.outerDoor.z - berth[0].door.pos.z),
                1000.0f * (berth[1].room.outerDoor.z - berth[1].door.pos.z));
            SetBerth(berth);
        }

        // While the player is in the chamber, nothing changes.
        void UpdateBerth(RE::PlayerCharacter& player, double nowMs)
        {
            const auto  home = Engine::GetPlayerHomeShipSafe(&player);
            auto* const partner = home ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
            const auto  homeId = partner ? home->GetFormID() : 0u;
            const auto  partnerId = partner ? partner->GetFormID() : 0u;
            if (g_isBerthOutdated.exchange(false) || g_search.homeId != homeId || g_search.partnerId != partnerId) {
                g_search = { .homeId = homeId, .partnerId = partnerId };
                g_wasOutForSave = false;
                SetBerth(std::nullopt);
            }
            // The rooms would be in the way of the rays.
            if (partner && IsChosen() && nowMs >= g_noRoomsUntilMs && !g_isOut && !GetBerth()) {
                AdvanceSearch(player, *home, *partner, nowMs);
            }
        }

        // Somebody stands where a room goes, or the player would see it appear.
        [[nodiscard]] bool IsOccupied(const Berth& berth, RE::PlayerCharacter& player)
        {
            constexpr float kMarginMeters = 1.0f;
            const auto      isIn = [&](const RE::Actor& actor) {
                return std::ranges::any_of(berth, [&](const Vessel& vessel) { return IsInRoom(vessel, actor, kMarginMeters); });
            };
            if (isIn(player)) {
                return true;
            }
            const auto view = Engine::GetCameraView(player);
            const auto isSeen = [&](const Vessel& vessel) {
                return player.parentCell->GetFormID() == vessel.cellId && IsLookingAtRoom(vessel.room, view.camera, view.dir);
            };
            // They have seen it go for a save a moment ago.
            if (!g_wasOutForSave && std::ranges::any_of(berth, isSeen)) {
                return true;
            }
            const auto* const lists = RE::ProcessLists::GetSingleton();
            return lists && std::ranges::any_of(lists->highActorHandles, [&](const auto& handle) {
                const auto actor = handle.get();
                return actor && isIn(*actor);
            });
        }

        void PutAway(const char* reason)
        {
            constexpr double kTryAgainMs = 10'000.0;

            const auto* const player = RE::PlayerCharacter::GetSingleton();
            if (!IsOut() || !player || !player->parentCell || IsChamber(player->parentCell) || DockedCrossing::IsPending()) {
                return;
            }
            g_isPuttingAway = true;
            bool isStowed = true;
            for (const auto side : kSides) {
                if (auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(AirlockRooms::GetOuterDoorId(side))) {
                    Engine::ShutTransitionDoor(*door);
                }
                isStowed = AirlockRooms::Stow(side) && isStowed;
            }
            g_isPuttingAway = false;
            g_wasOutForSave = g_isSaving;
            g_isOut = !isStowed;
            if (!isStowed) {
                g_nextTickMs = Engine::NowMs() + kTryAgainMs;
            }
            REX::DEBUG("[DockedAirlock] The rooms go back ({}), complete={}", reason, isStowed);
        }

        void PutInPlace(const Berth& berth, double nowMs)
        {
            constexpr double kTryAgainMs = 60'000.0;

            if (!AirlockRooms::Check()) {
                REX::ERROR("[DockedAirlock] No airlock for now. Another save can help, or the main menu, where the game loads its plugins again");
                g_noRoomsUntilMs = std::numeric_limits<double>::infinity();
                return;
            }
            g_isOut = true;
            const bool isInPlace = std::ranges::all_of(berth, [](const Vessel& vessel) {
                auto* const cell = FindCell(vessel);
                return cell && AirlockRooms::PutAt(vessel.room, *cell);
            });
            if (!isInPlace) {
                g_noRoomsUntilMs = nowMs + kTryAgainMs;
                PutAway("a part has not arrived");
                return;
            }
            g_wasOutForSave = false;
            REX::DEBUG("[DockedAirlock] The rooms are at docking doors 0x{:08X} and 0x{:08X}", berth[0].dockingDoorId, berth[1].dockingDoorId);
        }

        [[nodiscard]] PlayerPlace FindPlace(const RE::PlayerCharacter& player)
        {
            if (IsChamber(player.parentCell)) {
                return PlayerPlace::kChamber;
            }
            const auto ship = Engine::GetShipOfCell(player.parentCell);
            const auto shipId = ship ? ship->GetFormID() : 0u;
            if (shipId == 0u || (shipId != g_search.homeId && shipId != g_search.partnerId)) {
                return PlayerPlace::kElsewhere;
            }
            g_cameFrom = shipId == g_search.homeId ? AirlockSide::kShip : AirlockSide::kStation;
            return PlayerPlace::kVessel;
        }

        // The vessel ahead was loaded before the player went into the chamber. But once the way there has closed, the only one is
        // back to the ship, which the game may have unloaded behind them.
        void LoadWayOut(const Berth& berth, RE::PlayerCharacter& player, double nowMs)
        {
            constexpr double kAskAgainMs = 1000.0;

            const auto  side = IsOpenBetween(berth, player) ? OtherSide(g_cameFrom) : AirlockSide::kShip;
            const auto& vessel = berth[std::to_underlying(side)];
            if (!IsUnloaded(FindCell(vessel)) || nowMs < g_nextLoadMs) {
                return;
            }
            g_nextLoadMs = nowMs + kAskAgainMs;
            REX::INFO("[DockedAirlock] Loading vessel 0x{:08X} again, which is the way out of the chamber", vessel.shipId);
            (void)Engine::AttachSpaceshipInteriorCell(RE::TESForm::LookupByID<RE::TESObjectREFR>(vessel.shipId));
        }

        void UpdateRooms(RE::PlayerCharacter& player, double nowMs)
        {
            if (!IsChamber(player.parentCell)) {
                UpdateBerth(player, nowMs);
            } else if (const auto berth = GetBerth(); berth && !DockedCrossing::IsPending()) {
                LoadWayOut(*berth, player, nowMs);
            }
            const auto   berth = GetBerth();
            const auto   place = FindPlace(player);
            AirlockFacts facts{
                .isWanted = IsChosen() && berth && nowMs >= g_noRoomsUntilMs && IsOpenBetween(*berth, player),
                .isStowed = !g_isOut,
                .isCrossing = DockedCrossing::IsPending(),
                .isSaving = g_isSaving || Engine::IsSaveLoadManagerAutosavePending(),
                .isBusy = ShipTransitionController::GetSingleton().IsInMenuOrLoading(),
                .player = place,
            };
            if (!facts.isStowed && berth) {
                facts.isInPlace = std::ranges::all_of(*berth, [](const Vessel& vessel) {
                    const auto* const cell = FindCell(vessel);
                    return cell && AirlockRooms::IsAt(vessel.room, *cell);
                });
            } else if (facts.isStowed && facts.isWanted) {
                facts.isOccupied = IsOccupied(*berth, player) || !DockedCrossing::CanStart(player);
            }

            switch (NextAirlockStep(facts)) {
            case AirlockStep::kMount:
                PutInPlace(*berth, nowMs);
                break;
            case AirlockStep::kStow:
                PutAway(facts.isWanted ? "out of place" : "no longer wanted");
                break;
            case AirlockStep::kNone:
                break;
            }
        }

        // For an outer door the side it stands on, and for an inner one the side it leads to.
        struct AirlockDoor
        {
            AirlockSide side;
            bool        isInner;

            [[nodiscard]] AirlockSide LeadsTo() const noexcept { return isInner ? side : OtherSide(side); }
        };

        [[nodiscard]] std::optional<AirlockDoor> FindDoor(std::uint32_t doorId)
        {
            if (const auto side = AirlockRooms::FindOuterDoor(doorId)) {
                return AirlockDoor{ *side, false };
            }
            if (const auto side = AirlockRooms::FindInnerDoor(doorId)) {
                return AirlockDoor{ *side, true };
            }
            return std::nullopt;
        }

        [[nodiscard]] AirlockDoorAnswer Answer(const RE::TESObjectREFR& ref, const AirlockDoor& door, RE::PlayerCharacter& player)
        {
            const auto leadsTo = door.LeadsTo();
            const auto berth = GetBerth();
            const auto state = Engine::GetDoorOpenState(const_cast<RE::TESObjectREFR*>(&ref));
            return AnswerAirlockDoor({
                .isPlayer = true,
                .isInner = door.isInner,
                .isOpen = state == DoorOpenState::kOpen || state == DoorOpenState::kOpening,
                .isInRoom = berth && !door.isInner && IsInRoom((*berth)[std::to_underlying(door.side)], player),
                .isMoving = g_isPuttingAway || DockedCrossing::IsPending(),
                .isDocked = berth && IsOpenBetween(*berth, player),
                .isReady = berth && IsReady((*berth)[std::to_underlying(leadsTo)]) && (door.isInner || DockedCrossing::CanStart(player)),
                .leadsTo = leadsTo,
                .cameFrom = g_cameFrom,
            });
        }

        void ServiceWaitingDoor(RE::PlayerCharacter& player, double nowMs)
        {
            constexpr float  kReachMeters = 4.0f;
            constexpr double kTryAgainMs = 60'000.0;

            std::optional<WaitingDoor> waiting;
            {
                std::scoped_lock lock{ g_waitingMutex };
                waiting = g_waitingDoor;
            }
            if (!waiting) {
                return;
            }
            if (ShipTransitionController::GetSingleton().IsInMenuOrLoading()) {
                // Nothing may happen behind a menu, and the time in it does not count.
                KeepWaiting({ .doorId = waiting->doorId, .pressedMs = nowMs, .loadingMs = nowMs });
                return;
            }
            auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(waiting->doorId);
            const auto  door = FindDoor(waiting->doorId);
            if (!ref || !door || ref->parentCell != player.parentCell || ref->GetPosition().GetDistance(player.GetPosition()) > kReachMeters) {
                StopWaiting();
                return;
            }
            switch (Answer(*ref, *door, player)) {
            case AirlockDoorAnswer::kUse:
                StopWaiting();
                REX::DEBUG("[DockedAirlock] Door 0x{:08X} is used after {:.0f} ms", waiting->doorId, nowMs - waiting->pressedMs);
                (void)Engine::UseAsPlayer(player, *ref);
                break;
            case AirlockDoorAnswer::kRefuse:
                StopWaiting();
                break;
            case AirlockDoorAnswer::kWait: {
                const auto        berth = GetBerth();
                const auto* const cell = berth ? FindCell((*berth)[std::to_underlying(door->LeadsTo())]) : nullptr;
                const bool        isUnloaded = IsUnloaded(cell);
                if (!isUnloaded && !IsLoaded(cell)) {
                    waiting->loadingMs = nowMs;
                }
                if (!HasWaitedEnough({
                        .isInner = door->isInner,
                        .isUnloaded = isUnloaded,
                        .msSincePress = nowMs - waiting->pressedMs,
                        .msSinceLoading = nowMs - waiting->loadingMs,
                    })) {
                    KeepWaiting(*waiting);
                    break;
                }
                StopWaiting();
                REX::WARN("[DockedAirlock] What is behind door 0x{:08X} does not load", waiting->doorId);
                if (!IsChamber(player.parentCell)) {
                    // The docking door is behind the room, and that one always works.
                    g_noRoomsUntilMs = nowMs + kTryAgainMs;
                } else if (const auto home = Engine::GetPlayerHomeShipSafe(&player); !home || !Engine::MoveIntoShip(player, *home)) {
                    REX::ERROR("[DockedAirlock] The game does not take the player back to their ship either");
                }
                break;
            }
            }
        }

        // False while the game takes no tasks.
        [[nodiscard]] bool AskToPutAway(const char* reason)
        {
            auto* const queue = RE::BSService::TaskQueue::GetSingleton();
            if (!queue || !RE::BSService::TaskQueue::IsQueueEnabled()) {
                return false;
            }
            queue->AddTask([reason]() {
                if (RE::BSService::TaskQueue::GetDrainOwnerThreadID() == ::GetCurrentThreadId()) {
                    PutAway(reason);
                }
            });
            return true;
        }

        // Saves do without the rooms, so that they also work when the mod is gone. What fails here is put right as the save
        // loads, which is better than no save. False when the player has set out for the chamber meanwhile.
        [[nodiscard]] bool PutAwayForSave()
        {
            using namespace std::chrono_literals;
            constexpr int kAttempts = 3;  // a task that another thread is just adding can hide the one from here

            g_isSaving = true;
            bool isOnGameThread = true;
            for (int attempt = 0; attempt < kAttempts && IsOut() && isOnGameThread; ++attempt) {
                isOnGameThread = Engine::RunTaskNow([] { PutAway("a save"); });
            }
            // The console saves on a thread of its own. The game goes on meanwhile and does it with its next frame.
            if (!isOnGameThread && AskToPutAway("a save")) {
                const auto until = std::chrono::steady_clock::now() + 1s;
                while (IsOut() && !IsInUse() && std::chrono::steady_clock::now() < until) {
                    std::this_thread::sleep_for(5ms);
                }
                if (IsInUse()) {
                    g_isSaving = false;
                    return false;
                }
            }
            if (IsOut()) {
                REX::WARN("[DockedAirlock] The game saves with the rooms at the docking doors");
            }
            return true;
        }

        // The game does not ask again after this, and has not touched the file yet that the save replaces.
        struct MaySaveGame
        {
            static bool Modified(RE::BGSSaveLoadManager* manager, bool isAutosave)
            {
                return Original(manager, isAutosave) && !IsInUse() && PutAwayForSave();
            }

            static inline REL::THook Original{ RE::ID::BGSSaveLoadManager::SaveGame, Engine::Offsets::kSaveGameMayCall, Modified };
        };

        // A save in the chamber would put the player back into a room that leads nowhere. The game's menus and its own saves ask
        // ahead, and then say that saving is not possible.
        template <std::uint64_t Caller, std::ptrdiff_t Offset>
        struct MaySave
        {
            static bool Modified(RE::BGSSaveLoadManager* manager, bool isAutosave)
            {
                return Original(manager, isAutosave) && !IsInUse();
            }

            static inline REL::THook Original{ REL::ID(Caller), Offset, Modified };
        };
        using MayQuickSave = MaySave<Engine::IDs::SaveMgr_CommitQuickSave, Engine::Offsets::kCommitQuickSaveMayCall>;
        using MayAutoSave = MaySave<Engine::IDs::SaveMgr_CommitAutoSave, Engine::Offsets::kCommitAutoSaveMayCall>;
        using MayListSave = MaySave<Engine::IDs::PauseMenu_BuildList, Engine::Offsets::kPauseMenuListMayCall>;
        using MaySaveAndQuit = MaySave<Engine::IDs::PauseMenu_QuitToMenu, Engine::Offsets::kQuitToMenuMayCall1>;
        using MaySaveAndQuitAfterAll = MaySave<Engine::IDs::PauseMenu_QuitToMenu, Engine::Offsets::kQuitToMenuMayCall2>;
        using MaySaveAndQuitToDesktop = MaySave<Engine::IDs::PauseMenu_QuitToDesktop, Engine::Offsets::kQuitToDesktopMayCall>;
        using MaySaveFromConsole = MaySave<Engine::IDs::Console_SaveAndQuit, Engine::Offsets::kConsoleSaveMayCall>;
    }

    void OnPluginLoad()
    {
        g_areHooksInstalled = TransitionCellRefDeferral::AreHooksInstalled() && DockedCrossing::AreHooksInstalled() &&
                              Engine::AreInstalled<MaySaveGame, MayQuickSave, MayAutoSave, MayListSave, MaySaveAndQuit,
                                  MaySaveAndQuitAfterAll, MaySaveAndQuitToDesktop, MaySaveFromConsole>();
        if (!g_areHooksInstalled) {
            // Without an airlock the calls pass through. A jump that another mod has put in place of one would not come back.
            auto* const store = REL::FHookStore::GetSingleton();
            store->Disable(REL::EHookType::JMP5);
            store->Disable(REL::EHookType::JMP6);
            REX::ERROR("[DockedAirlock] Not every hook could be installed, so docked ships have no airlock");
        }
    }

    void OnDataLoaded()
    {
        if (!g_areHooksInstalled) {
            return;
        }
        if (!AirlockRooms::FindPlugin()) {
            REX::INFO("[DockedAirlock] {} is not installed, so docked ships have no airlock", AirlockPlugin::kFileName);
            return;
        }
        REX::INFO("[DockedAirlock] {} found, complete={}, docked airlocks are {}", AirlockPlugin::kFileName, AirlockRooms::Check(),
            IsChosen() ? "on" : "off");
    }

    bool IsChamber(const RE::TESObjectCELL* cell) noexcept
    {
        return AirlockRooms::IsChamber(cell);
    }

    bool IsAirlockDoor(std::uint32_t doorId) noexcept
    {
        return AirlockRooms::FindOuterDoor(doorId) || AirlockRooms::FindInnerDoor(doorId);
    }

    bool IsInnerDoor(std::uint32_t doorId) noexcept
    {
        return AirlockRooms::FindInnerDoor(doorId).has_value();
    }

    std::uint32_t FindDockingDoorBehind(std::uint32_t doorId)
    {
        const auto side = AirlockRooms::FindOuterDoor(doorId);
        const auto berth = side ? GetBerth() : std::nullopt;
        if (!berth) {
            return 0u;
        }
        // The docking door of the other vessel leads to it.
        auto* const      other = RE::TESForm::LookupByID<RE::TESObjectREFR>((*berth)[std::to_underlying(OtherSide(*side))].dockingDoorId);
        Engine::DoorInfo info{};
        return other && Engine::InspectDoor(other, info) ? info.linkedDoorHandle : 0u;
    }

    bool IsOut() noexcept
    {
        return g_isOut && AirlockRooms::HasPlugin();
    }

    bool IsInUse()
    {
        const auto* const player = RE::PlayerCharacter::GetSingleton();
        return DockedCrossing::IsPending() || (player && IsChamber(player->parentCell));
    }

    bool IsPlayerInside()
    {
        if (IsInUse()) {
            return true;
        }
        const auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto        berth = IsOut() && player && player->parentCell ? GetBerth() : std::nullopt;
        return berth && std::ranges::any_of(*berth, [player](const Vessel& vessel) { return IsInRoom(vessel, *player); });
    }

    bool MayTakeAlong(const RE::TESObjectREFR& ref)
    {
        const auto  door = FindDoor(ref.GetFormID());
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (!door || !player) {
            return true;
        }
        if (g_isPuttingAway || DockedCrossing::IsPending() || player->parentCell != ref.parentCell) {
            return false;
        }
        const auto berth = GetBerth();
        return berth && IsReady((*berth)[std::to_underlying(OtherSide(door->side))]) && DockedCrossing::CanStart(*player);
    }

    AirlockDoorAnswer OnDoorUse(const RE::TESObjectREFR& ref, const RE::TESObjectREFR& activator)
    {
        const auto door = FindDoor(ref.GetFormID());
        if (!door) {
            return AirlockDoorAnswer::kUse;
        }
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (!player || &activator != player) {
            return AirlockDoorAnswer::kRefuse;
        }
        const auto answer = Answer(ref, *door, *player);
        if (answer == AirlockDoorAnswer::kWait) {
            std::scoped_lock lock{ g_waitingMutex };
            if (!g_waitingDoor || g_waitingDoor->doorId != ref.GetFormID()) {
                const double nowMs = Engine::NowMs();
                g_waitingDoor = WaitingDoor{ .doorId = ref.GetFormID(), .pressedMs = nowMs, .loadingMs = nowMs };
            }
        } else {
            StopWaiting();
        }
        if (answer == AirlockDoorAnswer::kRefuse) {
            Engine::SayCannotUse();
        }
        REX::DEBUG("[DockedAirlock] Door 0x{:08X} used, answer={}", ref.GetFormID(), std::to_underlying(answer));
        return answer;
    }

    void OnFrame(double nowMs)
    {
        constexpr double kTickMs = 100.0;

        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (!g_areHooksInstalled || Engine::IsWorldGoingAway() || !player || !player->parentCell || player->IsDead() ||
            ShipTransitionController::GetSingleton().IsPositionPlayerInFlight()) {
            return;
        }
        if (g_isPluginOutdated.exchange(false)) {
            (void)AirlockRooms::FindPlugin();
        }
        if (!AirlockRooms::HasPlugin()) {
            return;
        }
        DockedCrossing::OnFrame(nowMs);
        ServiceWaitingDoor(*player, nowMs);
        if (nowMs >= g_nextTickMs) {
            g_nextTickMs = nowMs + kTickMs;
            UpdateRooms(*player, nowMs);
        }
    }

    void PutAwaySoon(const char* reason)
    {
        if (IsOut()) {
            (void)AskToPutAway(reason);  // otherwise OnFrame does it as soon as it can
        }
    }

    void OnSaved()
    {
        g_isSaving = false;
    }

    void OnShipChanged()
    {
        g_isBerthOutdated = true;
        PutAwaySoon("the ship changes");
    }

    void Forget()
    {
        AirlockRooms::ForgetPlugin();
        g_isPluginOutdated = true;
        g_noRoomsUntilMs = 0.0;
        g_isOut = true;
        g_isBerthOutdated = true;
        StopWaiting();
        DockedCrossing::Forget();
    }
}
