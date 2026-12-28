#include "BayAirlock.h"

#include "CompanionArrival.h"
#include "LadderHatch.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

namespace OSF::Seamless::BayAirlock
{
    namespace
    {
        using Action = AirlockCycle::Action;
        using Phase = AirlockCycle::Phase;
        using Sound = RE::BGSAudio::AkSoundEngine;

        struct Session
        {
            Passage       passage{};
            std::uint32_t rampId{ 0 };
            float         waitMeters{ 0.0f };  // how far from the door the player still waits for it
            AirlockCycle  cycle{};
            bool          isWarning{ false };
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

        std::mutex             g_mutex;
        std::optional<Session> g_session;
        std::vector<Mark>      g_marks;
        double                 g_lastMs{ 0.0 };
        std::atomic<int>       g_looksLeft{ 0 };  // for whoever a save still had inside
        double                 g_lookedMs{ 0.0 };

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

        // They stay on the ramp for as long as the player is at the door, so it is no use to wait. The game leaves companions
        // outside while they fight, and strangers are not for this mod to move.
        [[nodiscard]] bool BringCompanionsIn(const std::vector<Engine::BayRamp::Visitor>& visitors)
        {
            const bool canCome = std::ranges::all_of(visitors, [](const auto& visitor) {
                const auto* const actor = RE::TESForm::LookupByID<RE::Actor>(visitor.formId);
                return actor && Engine::IsCompanion(*actor) && !actor->combatController;
            });
            if (canCome) {
                for (const auto& [formId, wayOff] : visitors) {
                    (void)Engine::SetActorPosition(RE::TESForm::LookupByID<RE::Actor>(formId), ToNiPoint3(wayOff));
                    REX::DEBUG("[Airlock] 0x{:08X} comes off the ramp", formId);
                }
            }
            return canCome;
        }

        // For whoever is not in the bay, this only takes back what is left of an earlier time.
        void SetMarks(const std::vector<std::uint32_t>& inBay, double nowMs)
        {
            std::scoped_lock lock{ g_mutex };
            for (auto& mark : g_marks) {
                mark.isInBay = std::ranges::contains(inBay, mark.actorId);
            }
            for (const auto actorId : inBay) {
                if (!std::ranges::contains(g_marks, actorId, &Mark::actorId)) {
                    g_marks.push_back({ .actorId = actorId, .isInBay = true, .wantedMs = nowMs });
                }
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

            if (g_looksLeft == 0 || nowMs - g_lookedMs < kLookAgainMs) {
                return;
            }
            --g_looksLeft;
            g_lookedMs = nowMs;
            const auto       leftInside = Engine::FindLeftInsideAirlock(player);
            std::scoped_lock lock{ g_mutex };
            for (const auto actorId : leftInside) {
                if (!std::ranges::contains(g_marks, actorId, &Mark::actorId)) {
                    REX::INFO("[Airlock] The save still had 0x{:08X} inside, so that ends now", actorId);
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

    std::optional<Engine::BayRamp> PrepareRamp(
        RE::TESObjectREFR& outsideDoor, RE::TESObjectREFR* ship, const RE::PlayerCharacter& player, bool isBoarding)
    {
        const auto doorBase = outsideDoor.GetBaseObject();
        if (!doorBase || !HasBayRamp(doorBase->GetFormID())) {
            return std::nullopt;
        }
        std::optional<Engine::BayRamp> ramp;
        const char*                    skipped = nullptr;
        if (!Engine::IsAirUnsafeAt(outsideDoor)) {
            skipped = "the air outside is safe";
        } else if (ramp = Engine::FindBayRamp(outsideDoor, ship, player); !ramp) {
            skipped = "it has no ramp of its own";
        } else if (!Engine::HasDoorAnimGraph(FindLoadedRef(ramp->refFormId))) {
            skipped = "the ramp cannot move";
        } else if (!ramp->visitors.empty() && !(isBoarding && BringCompanionsIn(ramp->visitors))) {
            skipped = "somebody is on the ramp";
        }
        if (skipped) {
            REX::DEBUG("[Airlock] Not at door 0x{:08X}: {} (0x{:08X})", outsideDoor.GetFormID(), skipped,
                ramp && !ramp->visitors.empty() ? ramp->visitors.front().formId : 0u);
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
                .rampId = ramp.refFormId,
                .waitMeters = passage.isBoarding ? ramp.spec.metersToHinge + 0.5f : kInsideMeters,
        };
        session.cycle.Start(passage.isBoarding);
        if (const auto last = GetSession(); last && last->rampId != ramp.refFormId) {
            Abort("another bay opens");
        }
        {
            std::scoped_lock lock{ g_mutex };
            g_session = session;
        }
        // The player comes first. Suit Protocol takes a companion who is inside without them for one that the game has forgotten.
        std::vector<std::uint32_t> inBay;
        if (passage.isBoarding) {
            inBay.push_back(RE::PlayerCharacter::GetSingleton()->GetFormID());
            inBay.append_range(ramp.companions);
        }
        SetMarks(inBay, Engine::NowMs());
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
            UpdateMarks(false, true, nowMs);
            return {};
        }

        const Passage passage = before->passage;
        auto* const   ramp = FindLoadedRef(before->rampId);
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

        const AirlockCycle::Input input{
            .ramp = rampState,
            // Companions are still in the bay until they come after the player.
            .isBayInUse = isBayInUse || LadderHatch::Holds(passage.doorId) || (passage.isBoarding && CompanionArrival::IsWaiting()),
            .isDoorAjar = IsAjar(passage.doorId) || IsAjar(passage.otherDoorId),
            .isDoorShutting = isDoorShutting,
            .isPlayerInBay = isPlayerInBay,
            .isPlayerWaiting = door && !player->IsDead() && isPlayerInBay == passage.isBoarding &&
                               player->GetPosition().GetDistance(door->GetPosition()) <= before->waitMeters,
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
            isWarning = IsAirlockWarning(cycle.GetPhase(), isDoorShutting, isPlayerInBay);
            g_session->isWarning = isWarning;
            if (cycle.GetPhase() == Phase::kIdle) {
                g_session.reset();
            }
        }
        if (action != Action::kNone || cycle.GetPhase() != before->cycle.GetPhase()) {
            REX::DEBUG("[Airlock] STEP action={} phase={} sealed={} rampState={} bayInUse={} doorAjar={} waiting={}",
                static_cast<unsigned>(action), static_cast<unsigned>(cycle.GetPhase()), cycle.IsSealed(),
                static_cast<unsigned>(rampState), input.isBayInUse, input.isDoorAjar, input.isPlayerWaiting);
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
            REX::WARN("[Airlock] Ramp 0x{:08X} did not come down, so it is put there", before->rampId);
            Engine::SetRampAtOnce(*ramp, true);
            break;
        case Action::kOpenDoor:
            if (!cycle.IsSealed()) {
                REX::WARN("[Airlock] Ramp 0x{:08X} did not come up (state {}), so the door opens without it",
                    before->rampId, static_cast<unsigned>(rampState));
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
        if (!session) {
            return;
        }
        // Even if it still looks as if it were down: it may only just have been told to come up.
        if (auto* const ramp = FindLoadedRef(session->rampId); ramp && Engine::IsShipStillLanded(session->passage.shipId)) {
            Engine::SetRampAtOnce(*ramp, true);
        }
        constexpr std::int32_t kFadeMs = 300;
        Sound::StopPlayingID(g_bells.exchange(0u), kFadeMs);
        REX::DEBUG("[Airlock] ABORT ({})", reason ? reason : "");
    }

    void OnLoaded()
    {
        constexpr int kLooks = 10;
        g_looksLeft = kLooks;
    }

    void Forget()
    {
        std::scoped_lock lock{ g_mutex };
        g_session.reset();
        g_marks.clear();
    }
}
