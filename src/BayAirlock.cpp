#include "BayAirlock.h"

#include "CompanionArrival.h"
#include "LadderHatch.h"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace OSF::Seamless::BayAirlock
{
    namespace
    {
        using Action = AirlockCycle::Action;
        using Phase = AirlockCycle::Phase;
        using Sound = RE::BGSAudio::AkSoundEngine;
        using Visitor = Engine::BayVisitors::Visitor;

        struct Session
        {
            Passage         passage{};
            Engine::BayRamp ramp{};
            float           waitMeters{ 0.0f };  // how far from the door the player still waits for it
            AirlockCycle    cycle{};
            bool            isWarning{ false };
        };

        // Someone who counts as inside an airlock because of this mod: the player, or a companion in the bay with them. Scripts
        // can be late, so what was asked for may still happen after it is no longer wanted.
        struct Mark
        {
            std::uint32_t actorId{ 0 };
            bool          isInBay{ false };  // this time
            double        askedMs{ 0.0 };
            double        wantedMs{ 0.0 };
        };

        std::mutex                 g_mutex;
        std::optional<Session>     g_session;
        std::vector<Mark>          g_marks;
        std::vector<std::uint32_t> g_held;  // companions who stand still while the ramp moves
        double                     g_lastMs{ 0.0 };
        std::atomic<int>           g_looksLeft{ 0 };  // for whoever is still inside after a load
        double                     g_lookedMs{ 0.0 };

        std::atomic<Sound::AkPlayingID> g_bells{ 0u };

        [[nodiscard]] std::optional<Session> GetSession()
        {
            std::scoped_lock lock{ g_mutex };
            return g_session;
        }

        [[nodiscard]] bool IsForDoor(const Session& session, std::uint32_t doorId)
        {
            return doorId != 0u && (doorId == session.passage.doorId || doorId == session.passage.otherDoorId);
        }

        [[nodiscard]] RE::TESObjectREFR* FindLoadedRef(std::uint32_t formId)
        {
            auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(formId);
            return ref && !ref->IsDisabled() && !ref->IsDeleted() ? ref : nullptr;
        }

        [[nodiscard]] bool IsAjar(std::uint32_t doorId)
        {
            const auto state = Engine::GetDoorOpenState(FindLoadedRef(doorId));
            return state == DoorOpenState::kOpen || IsDoorMoving(state);
        }

        // What the big doors of the game's own airlocks play: five beats and a last bell, 5 s in all. The bay is small, so they
        // ring around the player, as loud as the game has them.
        void RingBells()
        {
            constexpr const char* kEvent = "DRS_GenAirlock_DoorA_Double_Close_Beeps";
            g_bells = Sound::PostEvent(Sound::GetIDFromString(kEvent), Sound::kPlayerGameObject);
            REX::DEBUG("[Airlock] BELLS playing={}", g_bells.load());
        }

        void StopBells()
        {
            constexpr std::int32_t kFadeMs = 300;
            Sound::StopPlayingID(g_bells.exchange(0u), kFadeMs);
        }

        // The game leaves companions outside while they fight, and strangers are not for this mod to move.
        [[nodiscard]] bool CanBringIn(const Visitor& visitor)
        {
            const auto* const actor = RE::TESForm::LookupByID<RE::Actor>(visitor.formId);
            return actor && Engine::IsCompanion(*actor) && !actor->combatController;
        }

        // Companions stay on the ramp for as long as the player is at the door, so it is no use to wait for them. On its way down
        // only those below it are in danger.
        void BringCompanionsIn(
            const Engine::BayRamp& ramp, const RE::PlayerCharacter& player, bool isRaising, Engine::BayVisitors& visitors)
        {
            std::erase_if(visitors.onRamp, [&](const Visitor& visitor) {
                const bool isBelow = !IsCarriedByBayRamp(ramp.spec, ramp.doorPos, ramp.rampPos, visitor.pos);
                if (!CanBringIn(visitor) || !(isRaising || isBelow)) {
                    return false;
                }
                std::vector<Vec3> others;
                std::ranges::transform(visitors.inBay, std::back_inserter(others), &Visitor::pos);
                const Vec3 spot =
                    FindSpotInBay(ramp.spec, ramp.doorPos, ramp.rampPos, visitor.pos, ToVec3(player.GetPosition()), others);
                (void)Engine::SetActorPosition(RE::TESForm::LookupByID<RE::Actor>(visitor.formId), ToNiPoint3(spot));
                REX::DEBUG("[Airlock] 0x{:08X} comes off the ramp from ({:.2f},{:.2f},{:.2f})",
                    visitor.formId, visitor.pos.x, visitor.pos.y, visitor.pos.z);
                visitors.inBay.push_back({ visitor.formId, spot });
                return true;
            });
        }

        // They keep a distance from the player and would walk back onto the ramp. Whoever is not in the list any more may go on.
        void HoldStill(std::span<const Visitor> visitors)
        {
            std::vector<std::uint32_t> before;
            {
                std::scoped_lock lock{ g_mutex };
                before = std::exchange(g_held, {});
            }
            std::vector<std::uint32_t> held;
            for (const auto& visitor : visitors) {
                auto* const actor = RE::TESForm::LookupByID<RE::Actor>(visitor.formId);
                if (!CanBringIn(visitor) || (Engine::IsRestrained(*actor) && !std::ranges::contains(before, visitor.formId))) {
                    continue;  // a quest may hold them too
                }
                if (!Engine::IsRestrained(*actor)) {
                    Engine::SetRestrained(*actor, true);
                    REX::DEBUG("[Airlock] 0x{:08X} stands still at ({:.2f},{:.2f},{:.2f})",
                        visitor.formId, visitor.pos.x, visitor.pos.y, visitor.pos.z);
                }
                held.push_back(visitor.formId);
            }
            for (const auto actorId : before) {
                auto* const actor = std::ranges::contains(held, actorId) ? nullptr : RE::TESForm::LookupByID<RE::Actor>(actorId);
                if (actor) {
                    Engine::SetRestrained(*actor, false);
                    REX::DEBUG("[Airlock] 0x{:08X} may walk again", actorId);
                }
            }
            std::scoped_lock lock{ g_mutex };
            g_held = std::move(held);
        }

        // They stay marked until the next time, wherever they go in the bay. A suit that comes and goes can be seen and heard.
        void AddMark(std::uint32_t actorId, double nowMs)
        {
            std::scoped_lock lock{ g_mutex };
            if (const auto found = std::ranges::find(g_marks, actorId, &Mark::actorId); found != g_marks.end()) {
                found->isInBay = true;
            } else {
                g_marks.push_back({ .actorId = actorId, .isInBay = true, .wantedMs = nowMs });
            }
        }

        // The game's scripts can be slow, or take the keyword away again. So this keeps asking.
        void UpdateMarks(bool isBaySafe, bool isCycleOver, double nowMs)
        {
            constexpr double kAskAgainMs = 500.0;
            constexpr double kScriptsAreLateMs = 10000.0;

            std::vector<Mark> marks;
            {
                std::scoped_lock lock{ g_mutex };
                marks = g_marks;
            }
            for (auto& mark : marks) {
                auto* const actor = RE::TESForm::LookupByID<RE::Actor>(mark.actorId);
                const bool  isWanted = isBaySafe && mark.isInBay && actor && actor->parentCell && !actor->parentCell->IsInterior();
                const bool  isDone = !actor || Engine::IsInsideAirlock(*actor) == isWanted;
                if (isWanted) {
                    mark.wantedMs = nowMs;
                }
                if (!isDone && nowMs - mark.askedMs >= kAskAgainMs) {
                    Engine::SetInsideAirlock(*actor, isWanted);
                    REX::DEBUG("[Airlock] Asked for 0x{:08X} to count as inside={}", mark.actorId, isWanted);
                    mark.askedMs = nowMs;
                }

                std::scoped_lock lock{ g_mutex };
                const auto       found = std::ranges::find(g_marks, mark.actorId, &Mark::actorId);
                if (found == g_marks.end()) {
                    continue;  // a load has just begun
                }
                if (isCycleOver && isDone && nowMs - mark.wantedMs >= kScriptsAreLateMs) {
                    g_marks.erase(found);
                } else {
                    found->askedMs = mark.askedMs;
                    found->wantedMs = mark.wantedMs;
                }
            }
        }

        // Companions can take a moment to be there after a load.
        void ClearLeftoverMarks(RE::PlayerCharacter& player, double nowMs)
        {
            constexpr double kLookAgainMs = 500.0;

            // Forget can set it to 0 from another thread right before this counts down.
            if (g_looksLeft <= 0 || nowMs - g_lookedMs < kLookAgainMs) {
                return;
            }
            --g_looksLeft;
            g_lookedMs = nowMs;
            const auto       leftInside = Engine::FindLeftInsideAirlock(player);
            std::scoped_lock lock{ g_mutex };
            for (const auto actorId : leftInside) {
                if (!std::ranges::contains(g_marks, actorId, &Mark::actorId)) {
                    REX::INFO("[Airlock] 0x{:08X} still counts as inside after a load, so that ends now", actorId);
                    g_marks.push_back({ .actorId = actorId, .wantedMs = nowMs });
                }
            }
        }
    }

    bool IsRampRising(std::uint32_t doorId)
    {
        const auto session = GetSession();
        return session && session->cycle.GetPhase() == Phase::kRaising && IsForDoor(*session, doorId);
    }

    bool Holds(std::uint32_t doorId)
    {
        const auto session = GetSession();
        return session && session->cycle.IsBusy() && IsForDoor(*session, doorId);
    }

    bool IsBusy()
    {
        const auto session = GetSession();
        return session && session->cycle.IsBusy();
    }

    bool IsSealed()
    {
        const auto session = GetSession();
        return session && session->cycle.IsSealed();
    }

    bool IsActive()
    {
        return GetSession().has_value();
    }

    std::optional<Engine::BayRamp> FindUsableRamp(
        RE::TESObjectREFR& outsideDoor, RE::TESObjectREFR* ship, bool isBoarding)
    {
        const auto doorBase = outsideDoor.GetBaseObject();
        if (!doorBase || !HasBayRamp(doorBase->GetFormID())) {
            return std::nullopt;
        }
        std::optional<Engine::BayRamp> ramp;
        const char*                    skipped = nullptr;
        std::uint32_t                  takenBy = 0u;
        if (!Engine::IsAirUnsafeAt(outsideDoor)) {
            skipped = "the air outside is safe";
        } else if (ramp = Engine::FindBayRamp(outsideDoor, ship); !ramp) {
            skipped = "it has no ramp of its own";
        } else if (!Engine::HasDoorAnimGraph(FindLoadedRef(ramp->refFormId))) {
            skipped = "the ramp cannot move";
        } else {
            const auto onRamp = Engine::FindBayVisitors(*ramp).onRamp;
            const auto taker = std::ranges::find_if(onRamp, [&](const Visitor& visitor) { return !isBoarding || !CanBringIn(visitor); });
            if (taker != onRamp.end()) {
                skipped = "somebody is on the ramp";
                takenBy = taker->formId;
            }
        }
        if (skipped) {
            REX::DEBUG("[Airlock] Not at door 0x{:08X}: {} (0x{:08X})", outsideDoor.GetFormID(), skipped, takenBy);
            return std::nullopt;
        }
        return ramp;
    }

    void Start(const Passage& passage, const Engine::BayRamp& ramp)
    {
        constexpr float kInsideMeters = 6.0f;

        auto* const rampRef = FindLoadedRef(ramp.refFormId);
        const auto  state = Engine::GetDoorOpenState(rampRef);
        Session     session{
                .passage = passage,
                .ramp = ramp,
                .waitMeters = passage.isBoarding ? ramp.spec.metersToHinge + 0.5f : kInsideMeters,
        };
        session.cycle.Start(passage.isBoarding);
        if (const auto last = GetSession(); last && last->ramp.refFormId != ramp.refFormId) {
            Abort("another bay opens");
        }
        {
            std::scoped_lock lock{ g_mutex };
            g_session = session;
            for (auto& mark : g_marks) {
                mark.isInBay = false;
            }
        }
        if (rampRef && !passage.isBoarding && state != DoorOpenState::kClosed) {
            Engine::SetRampAtOnce(*rampRef, false);
        }
        REX::DEBUG("[Airlock] START dir={} door=0x{:08X} ramp=0x{:08X} rampState={}",
            passage.isBoarding ? "BoardDoor" : "ExitDoor", passage.doorId, ramp.refFormId, static_cast<unsigned>(state));
    }

    Update OnFrame(double nowMs, bool isBayInUse)
    {
        const double dtMs = std::clamp(nowMs - std::exchange(g_lastMs, nowMs), 0.0, 250.0);
        const auto* const main = RE::Main::GetSingleton();
        auto* const       player = RE::PlayerCharacter::GetSingleton();
        if (!main || main->quitGame || main->resetGame || main->isGameMenuPaused || !player || !player->parentCell) {
            return {};
        }
        ClearLeftoverMarks(*player, nowMs);

        const auto before = GetSession();
        if (!before) {
            HoldStill({});
            UpdateMarks(false, true, nowMs);
            return {};
        }

        const Passage passage = before->passage;
        const auto    rampId = before->ramp.refFormId;
        auto* const   ramp = FindLoadedRef(rampId);
        if (!ramp || !Engine::HasDoorAnimGraph(ramp) || !Engine::IsShipStillLanded(passage.shipId)) {
            REX::DEBUG("[Airlock] END, the ship has taken its ramp along");
            {
                std::scoped_lock lock{ g_mutex };
                g_session.reset();
            }
            const bool isWaiting = before->cycle.GetPhase() == Phase::kRaising;
            return { isWaiting ? Action::kGiveUp : Action::kNone, passage };
        }

        auto* const door = FindLoadedRef(passage.doorId);
        const auto  rampState = Engine::GetDoorOpenState(ramp);

        const bool isPlayerInBay = !player->parentCell->IsInterior();
        const bool isDoorShutting = Engine::GetDoorOpenState(door) == DoorOpenState::kClosing ||
                                    LadderHatch::StateOf(passage.doorId) == HatchOpenState::kShutting;

        // Nobody may be where the ramp moves, from the press until it is down again.
        const auto& [refFormId, spec, doorPos, rampPos] = before->ramp;
        const bool isRaising = before->cycle.GetPhase() == Phase::kRaising;
        const bool isRampDown = rampState == DoorOpenState::kOpen;
        auto       visitors = isRaising || !isRampDown ? Engine::FindBayVisitors(before->ramp) : Engine::BayVisitors{};
        if (rampState == DoorOpenState::kClosed) {
            // The bay reaches a little further then.
            std::erase_if(visitors.onRamp, [&](const Visitor& visitor) {
                const bool isInBay = IsCarriedByBayRamp(spec, doorPos, rampPos, visitor.pos);
                if (isInBay) {
                    visitors.inBay.push_back(visitor);
                }
                return isInBay;
            });
        }
        const bool isLowering = before->cycle.GetPhase() == Phase::kLowering;
        if ((isRaising && rampState != DoorOpenState::kClosed) || (isLowering && !isRampDown)) {
            BringCompanionsIn(before->ramp, *player, isRaising, visitors);
            HoldStill(visitors.inBay);
        } else {
            HoldStill({});
        }
        const auto taker = std::ranges::find_if(visitors.onRamp, [&](const Visitor& visitor) {
            return IsInWayOfBayRamp(spec, doorPos, rampPos, visitor.pos, isRaising, isRampDown);
        });
        const auto takenBy = taker != visitors.onRamp.end() ? taker->formId : 0u;
        if (passage.isBoarding && before->cycle.IsBusy()) {
            // The player comes first. Suit Protocol takes a companion who is inside without them for one that the game has
            // forgotten.
            AddMark(player->GetFormID(), nowMs);
            for (const auto& visitor : visitors.inBay) {
                if (const auto* const actor = RE::TESForm::LookupByID<RE::Actor>(visitor.formId); actor && Engine::IsCompanion(*actor)) {
                    AddMark(visitor.formId, nowMs);
                }
            }
        }

        const AirlockCycle::Input input{
            .ramp = rampState,
            // Companions come after the player a little later, through the bay.
            .isBayInUse = isBayInUse || LadderHatch::Holds(passage.doorId) || CompanionArrival::IsWaiting(),
            .isDoorAjar = IsAjar(passage.doorId) || IsAjar(passage.otherDoorId),
            .isDoorShutting = isDoorShutting,
            .isPlayerInBay = isPlayerInBay,
            .isPlayerWaiting = door && !player->IsDead() && isPlayerInBay == passage.isBoarding &&
                               player->GetPosition().GetDistance(door->GetPosition()) <= before->waitMeters,
            .isRampTaken = takenBy != 0u,
            .isShipLoaded = !isRaising || !passage.isBoarding ||
                            Engine::CellHasMountedSubScene(RE::TESForm::LookupByID<RE::TESObjectCELL>(passage.shipCellId)),
            .dtMs = dtMs,
        };

        AirlockCycle cycle{};
        Action       action = Action::kNone;
        bool         isWarning = false;
        {
            std::scoped_lock lock{ g_mutex };
            if (!g_session) {
                return {};  // a load has just begun
            }
            action = g_session->cycle.Update(input);
            cycle = g_session->cycle;
            isWarning = IsAirlockWarning(cycle.GetPhase(), isDoorShutting && cycle.IsSealed(), isPlayerInBay);
            g_session->isWarning = isWarning;
            if (cycle.GetPhase() == Phase::kIdle) {
                g_session.reset();
            }
        }
        if (action != Action::kNone || cycle.GetPhase() != before->cycle.GetPhase()) {
            REX::DEBUG("[Airlock] STEP action={} phase={} sealed={} rampState={} bayInUse={} doorAjar={} waiting={} takenBy=0x{:08X}",
                static_cast<unsigned>(action), static_cast<unsigned>(cycle.GetPhase()), cycle.IsSealed(),
                static_cast<unsigned>(rampState), input.isBayInUse, input.isDoorAjar, input.isPlayerWaiting, takenBy);
        }

        if (isWarning && !before->isWarning) {
            RingBells();
        }

        UpdateMarks(cycle.IsBaySafe(), false, nowMs);

        switch (action) {
        case Action::kRaiseRamp:
            Engine::SetOpenState(*ramp, false);
            break;
        case Action::kLowerRamp:
            Engine::SetOpenState(*ramp, true);
            break;
        case Action::kDropRamp:
            if (cycle.IsRampTaken()) {
                StopBells();
            } else {
                REX::WARN("[Airlock] Ramp 0x{:08X} did not come down, so it is put there", rampId);
            }
            Engine::SetRampAtOnce(*ramp, true);
            break;
        case Action::kOpenDoor:
            if (!cycle.IsSealed() && !cycle.IsRampTaken()) {
                REX::WARN("[Airlock] Ramp 0x{:08X} did not come up (state {}), so the door opens without it",
                    rampId, static_cast<unsigned>(rampState));
            }
            return { action, passage };
        case Action::kGiveUp:
            return { action, passage };
        case Action::kNone:
            break;
        }
        return {};
    }

    void Abort(const char* reason)
    {
        std::optional<Session> session;
        {
            std::scoped_lock lock{ g_mutex };
            session = std::exchange(g_session, std::nullopt);
        }
        HoldStill({});
        if (!session) {
            return;
        }
        // Even if it still looks as if it were down: it may only just have been told to come up.
        if (auto* const ramp = FindLoadedRef(session->ramp.refFormId); ramp && Engine::IsShipStillLanded(session->passage.shipId)) {
            Engine::SetRampAtOnce(*ramp, true);
        }
        StopBells();
        REX::DEBUG("[Airlock] ABORT ({})", reason ? reason : "");
    }

    void OnLoadEnded()
    {
        constexpr int kLooks = 10;
        g_looksLeft = kLooks;
    }

    void Forget()
    {
        g_looksLeft = 0;
        std::scoped_lock lock{ g_mutex };
        g_session.reset();
        g_marks.clear();
        g_held.clear();
    }
}
