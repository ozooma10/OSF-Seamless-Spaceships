#include "BayAirlock.h"

#include "CompanionArrival.h"
#include "LadderHatch.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>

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

        // Whether the player counts as inside an airlock because of this mod. Scripts can be late, so what was asked for may
        // still happen after it is no longer wanted.
        struct Mark
        {
            bool   isOurs{ false };
            double askedMs{ 0.0 };
            double wantedMs{ 0.0 };
        };

        std::mutex             g_mutex;
        std::optional<Session> g_session;
        Mark                   g_mark;
        double                 g_lastMs{ 0.0 };
        std::atomic<bool>      g_hasLoaded{ false };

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
                return actor && actor->boolBits.all(RE::Actor::BOOL_BITS::kPlayerTeammate) && !actor->combatController;
            });
            if (canCome) {
                for (const auto& [formId, wayOff] : visitors) {
                    (void)Engine::SetActorPosition(RE::TESForm::LookupByID<RE::Actor>(formId), ToNiPoint3(wayOff));
                    REX::DEBUG("[Airlock] 0x{:08X} comes off the ramp", formId);
                }
            }
            return canCome;
        }

        // A teleport takes the keyword away again, and the player may turn back in the doorway. So this keeps asking.
        void UpdateMark(RE::PlayerCharacter& player, bool isWanted, double nowMs)
        {
            constexpr double kAskAgainMs = 500.0;
            constexpr double kScriptsAreLateMs = 10000.0;

            Mark mark{};
            {
                std::scoped_lock lock{ g_mutex };
                if (isWanted) {
                    g_mark.isOurs = true;
                    g_mark.wantedMs = nowMs;
                }
                mark = g_mark;
            }
            if (!mark.isOurs) {
                return;
            }
            const bool isDone = Engine::IsInsideAirlock(player) == isWanted;
            const bool isAsking = !isDone && nowMs - mark.askedMs >= kAskAgainMs;
            if (isAsking) {
                Engine::SetInsideAirlock(player, isWanted);
                REX::DEBUG("[Airlock] Asked for the player to count as inside={}", isWanted);
            }

            std::scoped_lock lock{ g_mutex };
            if (isAsking) {
                g_mark.askedMs = nowMs;
            }
            if (!isWanted && isDone && nowMs - g_mark.wantedMs >= kScriptsAreLateMs) {
                g_mark = {};
            }
        }

        void ClearLeftoverMark(RE::PlayerCharacter& player, double nowMs)
        {
            if (!player.parentCell || !g_hasLoaded.exchange(false) || !Engine::IsInsideAirlock(player)) {
                return;
            }
            const auto ship = Engine::GetPlayerHomeShipSafe(&player);
            if (ship && Engine::IsBayRampNear(player, ship.get())) {
                REX::INFO("[Airlock] The save still had the player inside, so that ends now");
                std::scoped_lock lock{ g_mutex };
                g_mark = { .isOurs = true, .wantedMs = nowMs };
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
        ClearLeftoverMark(*player, nowMs);

        const auto before = GetSession();
        if (!before) {
            UpdateMark(*player, false, nowMs);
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

        const AirlockCycle::Input input{
            .ramp = rampState,
            // Companions are still in the bay until they come after the player.
            .isBayInUse = isBayInUse || LadderHatch::Holds(passage.doorId) || (passage.isBoarding && CompanionArrival::IsWaiting()),
            .isDoorAjar = IsAjar(passage.doorId) || IsAjar(passage.otherDoorId),
            .isPlayerWaiting = door && !player->IsDead() && player->parentCell->IsInterior() != passage.isBoarding &&
                               player->GetPosition().GetDistance(door->GetPosition()) <= before->waitMeters,
            .dtMs = dtMs,
        };

        const bool isPlayerInBay = !player->parentCell->IsInterior();
        const bool isDoorShutting = Engine::GetDoorOpenState(door) == DoorOpenState::kClosing ||
                                    LadderHatch::StateOf(passage.doorId) == HatchOpenState::kShutting;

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

        // The suit has to be on before the ramp comes down. So the player does not count as inside on the way out, or once
        // the door shuts and they are still in the bay.
        UpdateMark(*player, cycle.IsSealed() && cycle.IsBoarding() && isPlayerInBay && !isDoorShutting, nowMs);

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
        g_hasLoaded = true;
    }

    void Forget()
    {
        std::scoped_lock lock{ g_mutex };
        g_session.reset();
        g_mark = {};
    }
}
