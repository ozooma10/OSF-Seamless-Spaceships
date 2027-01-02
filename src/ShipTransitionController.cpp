#include "ShipTransitionController.h"

#include "ArrivalWaits.h"
#include "BayAirlock.h"
#include "CompanionArrival.h"
#include "Config.h"
#include "Crosshair.h"
#include "DockedAirlock.h"
#include "DockedCrossing.h"
#include "HatchPrompt.h"
#include "LadderClimb.h"
#include "LadderHatch.h"
#include "LightingBlend.h"
#include "NavObstacles.h"
#include "OSF/LocomotionAPI.h"
#include "OpenedDoors.h"
#include "SettingsMenu.h"
#include "ShipSubSceneManager.h"
#include "TransitionCellRefDeferral.h"
#include "VisualSnap.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_set>
#include <utility>
#include <vector>

namespace OSF::Seamless
{
    namespace
    {
        // How the player themself makes the move that is under way.
        struct Passage
        {
            enum class Kind
            {
                kNone,  // the game takes them there
                kWalk,
                kClimb,
                kFall,  // or jump or boost, through a ladder hatch
            };
            Kind  kind{ Kind::kNone };
            float fallStartZ{ 0.0f };  // for kFall, as seen from the far side
        };
        Passage g_passage{};

        [[nodiscard]] Vec3 GetCameraPos(const RE::PlayerCharacter& player)
        {
            const auto* const camera = RE::PlayerCamera::GetSingleton();
            return ToVec3(camera && camera->cameraRoot ? camera->cameraRoot->world.translate : player.GetPosition());
        }

        [[nodiscard]] Vec3 ReadWalkingVelocity(const RE::PlayerCharacter* player)
        {
            Vec3 velocity = Engine::GetActorVelocity(*player).value_or(Vec3{});
            velocity.z = 0.0f;
            return velocity;
        }

        // OSF Locomotion, where installed, owns the player's walking speed. A ship's interior has coordinates of its own, so
        // to it a crossing looks like a teleport. It would stop the player, who then takes half a second to get back up to
        // speed. It exports its API at kPostPostDataLoad and the first answer is kept, so do not call this earlier.
        void KeepWalkingSpeed(const Vec3& velocity)
        {
            constexpr std::uint32_t kKeepSpeedMs = 250u;  // it only needs the next frame it moves the player

            static const auto* const locomotion = []() -> const OSFLocomotionAPIv1* {
                const HMODULE module = ::GetModuleHandleW(L"OSF Locomotion.dll");
                if (!module) {
                    return nullptr;
                }
                const auto request = reinterpret_cast<OSF_RequestLocomotionAPI_t>(
                    ::GetProcAddress(module, "OSF_RequestLocomotionAPI"));
                const auto* const api = request ? request(OSF_LOCOMOTION_API_VERSION_1) : nullptr;
                return OSF_IsLocomotionAPIv1(api) ? api : nullptr;
            }();
            if (locomotion) {
                locomotion->NotifyTeleportCarry(velocity.x, velocity.y, 1u, kKeepSpeedMs);
            }
        }

        // Returns where the player stands afterwards. Without it they would cross below the cabin's floor.
        RE::NiPoint3 KeepOnBayFloor(RE::PlayerCharacter* player, const DoorwayFrame& frame)
        {
            auto pos = player->GetPosition();
            if (HasSlippedUnderBayFloor(frame, Vec3{ pos.x, pos.y, pos.z })) {
                const RE::NiPoint3 onFloor{ pos.x, pos.y, frame.doorAPos.z };
                const Vec3         velocity = ReadWalkingVelocity(player);
                if (Engine::SetActorPosition(player, onFloor)) {
                    // Being moved also stops the player.
                    (void)Engine::SetActorVelocity(*player, velocity);
                    REX::DEBUG("[Ship] Bay floor: lifted the player {:.2f} m", onFloor.z - pos.z);
                    pos = onFloor;
                }
            }
            return pos;
        }

        // Closing a door on the player shoves them through it and under the floor. Call this before. It does nothing for
        // anyone who is clear of it.
        void MoveOutOfDoorway(RE::PlayerCharacter& player, const DoorwayFrame& frame)
        {
            const auto pos = player.GetPosition();
            if (const auto clear = StepOutOfDoorway(frame, Vec3{ pos.x, pos.y, pos.z })) {
                (void)Engine::SetActorPosition(&player, RE::NiPoint3{ clear->x, clear->y, clear->z });
            }
        }

        // 0 for an interior
        [[nodiscard]] std::uint32_t GetOutdoorWorldId(const RE::TESObjectCELL& cell)
        {
            return !cell.IsInterior() && cell.cellWorldspace ? cell.cellWorldspace->GetFormID() : 0u;
        }

        // Outdoors the player's cell changes every 100 m, so only the world counts there.
        [[nodiscard]] bool IsStillThere(const RE::PlayerCharacter* player, std::uint32_t outdoorWorldId, std::uint32_t cellFormId)
        {
            const auto* const main = RE::Main::GetSingleton();
            const auto* const cell = player ? player->parentCell : nullptr;
            if (!main || main->quitGame || main->resetGame || !cell) {
                return false;
            }
            return outdoorWorldId != 0u ? GetOutdoorWorldId(*cell) == outdoorWorldId : cell->GetFormID() == cellFormId;
        }

        // A quest can bar a door while it stands open. The game only looks at that when somebody uses the door, so the bay has
        // to shut.
        [[nodiscard]] bool IsBarred(std::uint32_t doorFormId)
        {
            const auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorFormId);
            return door && Engine::IsDoorBarred(*door);
        }

        void LogBarredBay(std::uint32_t doorFormId)
        {
            REX::INFO("[Ship] Bay shuts again, door 0x{:08X} is locked or a quest has blocked it", doorFormId);
        }

        [[nodiscard]] bool IsSaveLoad(RE::SaveLoadEvent::OpType operation)
        {
            using enum RE::SaveLoadEvent::OpType;
            return operation == kLoadMostRecent || operation == kQuickload || operation == kLoad || operation == kLoadNamedFile;
        }

        // Doors and bay hulls whose collision is off because the player has to walk through where they stand.
        class PassableRefs
        {
        public:
            // Safe to repeat: the engine ignores a body that has already left its world.
            bool Add(RE::TESObjectREFR* ref)
            {
                if (!Engine::SetRefCollisionSuppressed(ref, true)) {
                    REX::WARN("[Ship] Could not make 0x{:08X} passable, it may block the doorway", ref->GetFormID());
                    return false;
                }
                std::scoped_lock lock{ m_mutex };
                if (std::ranges::find(m_formIds, ref->GetFormID()) == m_formIds.end()) {
                    m_formIds.push_back(ref->GetFormID());
                }
                return true;
            }

            void Remove(std::uint32_t formId)
            {
                {
                    std::scoped_lock lock{ m_mutex };
                    if (std::erase(m_formIds, formId) == 0u) {
                        return;
                    }
                }
                if (auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(formId);
                    ref && !ref->IsDisabled() && !ref->IsDeleted() &&
                    !Engine::SetRefCollisionSuppressed(ref, false)) {
                    // Normal when the ref lost its 3D in the meantime, because new 3D comes with its collision.
                    REX::DEBUG("[Ship] Could not make 0x{:08X} solid again", formId);
                }
            }

            // For a world that is being torn down, where nothing may be touched any more.
            void Forget()
            {
                std::scoped_lock lock{ m_mutex };
                m_formIds.clear();
            }

        private:
            std::mutex                 m_mutex;
            std::vector<std::uint32_t> m_formIds;
        };
        PassableRefs g_passableRefs;

        // It is not solid until the player is clear of it.
        [[nodiscard]] bool OpenBayDoorAtOnce(RE::TESObjectREFR& door)
        {
            if (!OpenedDoors::Open(door)) {
                return false;
            }
            (void)g_passableRefs.Add(&door);
            return true;
        }

        // Bay doors that loaded while the mod was off. They only have the game's own animation, which does not open them far
        // enough to walk through, until they load again.
        class UnopenableDoors
        {
        public:
            void Set(std::uint32_t formId, bool isUnopenable)
            {
                std::scoped_lock lock{ m_mutex };
                if (isUnopenable) {
                    m_formIds.insert(formId);
                } else {
                    m_formIds.erase(formId);
                }
            }

            [[nodiscard]] bool Contains(std::uint32_t formId) const
            {
                std::scoped_lock lock{ m_mutex };
                return m_formIds.contains(formId);
            }

        private:
            mutable std::mutex                m_mutex;
            std::unordered_set<std::uint32_t> m_formIds;
        };
        UnopenableDoors g_unopenableDoors;

        void RestoreHiddenRefById(std::uint32_t formId, const char* reason)
        {
            if (formId == 0u) {
                return;
            }
            if (auto* ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(formId);
                ref && !ref->IsDisabled() && !ref->IsDeleted()) {
                (void)Engine::SetRefVisualHidden(ref, false);
                REX::DEBUG("[Ship] Restored hidden ref 0x{:08X} ({})", formId, reason ? reason : "");
            }
            g_passableRefs.Remove(formId);
        }

        // False while the door has no 3D yet, which is normal until its cell has finished loading.
        [[nodiscard]] bool TryHideRefById(std::uint32_t formId)
        {
            auto* const ref = formId != 0u ? RE::TESForm::LookupByID<RE::TESObjectREFR>(formId) : nullptr;
            if (!ref || !Engine::SetRefVisualHidden(ref, true)) {
                return false;
            }
            (void)g_passableRefs.Add(ref);
            return true;
        }

        void ReleaseOpenDoor(std::uint32_t formId)
        {
            OpenedDoors::Remove(formId);
            g_passableRefs.Remove(formId);
        }

        void SnapCloseDoorRef(RE::TESObjectREFR* doorRef, bool instant, bool playSfx)
        {
            if (!doorRef || doorRef->IsDisabled() || doorRef->IsDeleted()) {
                return;
            }
            ReleaseOpenDoor(doorRef->GetFormID());
            const auto state = Engine::GetDoorOpenState(doorRef);
            if (IsDoorMoving(state)) {
                (void)Engine::ClearDoorAnimInProgress(doorRef);
            }
            if (state == DoorOpenState::kOpen || state == DoorOpenState::kOpening || instant) {
                (void)Engine::SetDoorOpenAnim(doorRef, false, instant);
                if (playSfx) {
                    Engine::PlayDoorCloseSound(doorRef);
                }
            }
        }

        // The player sees it through the near door for as long as that one takes to shut, so both have to shut the same way.
        void ShutFarDoor(std::uint32_t formId, bool instant, const char* reason)
        {
            RestoreHiddenRefById(formId, reason);
            SnapCloseDoorRef(RE::TESForm::LookupByID<RE::TESObjectREFR>(formId), instant, false);
        }

        // How long bay doors swing. Their longest closing clip has 97 frames, at 30 a second.
        constexpr double kBayShutsMs = 3500.0;

        // The most time that Papyrus gets to catch up after a load while the player crosses. The game's default is 500 ms.
        constexpr float kPostLoadUpdateMs = 2.0f;

        struct ScopedPostLoadBudget
        {
            RE::Setting* setting{ nullptr };
            float        savedValue{ 0.0f };
            bool         modified{ false };

            explicit ScopedPostLoadBudget(bool active) noexcept
            {
                if (!active) {
                    return;
                }
                setting = Engine::FindPapyrusPostLoadUpdateSetting();
                if (!setting) {
                    return;
                }
                savedValue = setting->GetFloat();
                if (kPostLoadUpdateMs < savedValue) {
                    setting->SetFloat(kPostLoadUpdateMs);
                    modified = true;
                }
            }

            ~ScopedPostLoadBudget() noexcept
            {
                if (modified && setting) {
                    setting->SetFloat(savedValue);
                }
            }
        };
    }

    ShipTransitionController& ShipTransitionController::GetSingleton()
    {
        static ShipTransitionController instance;
        return instance;
    }

    bool ShipTransitionController::OnPluginLoad()
    {
        ConfigManager::GetSingleton().LoadFromPluginDirectory();

        // SFSE::Init has already put them in. They only work together, so it is all of them or none.
        if (!AreHooksInstalled() || !ShipSubSceneManager::AreHooksInstalled() || !LightingBlend::AreHooksInstalled() ||
            !ArrivalWaits::AreHooksInstalled() || !CompanionArrival::AreHooksInstalled() ||
            !LadderClimb::AreHooksInstalled() || !LadderHatch::AreHooksInstalled() || !HatchPrompt::AreHooksInstalled() ||
            !Crosshair::AreHooksInstalled() || !OpenedDoors::AreHooksInstalled() || !NavObstacles::AreHooksInstalled() ||
            !TransitionCellRefDeferral::AreHooksInstalled() || !DockedAirlock::AreHooksInstalled()) {
            REL::FHookStore::GetSingleton()->Disable();
            REX::ERROR("[Hook] Not every hook could be installed, so the mod does nothing");
            return false;
        }
        REX::INFO("[Hook] Installed");
        return true;
    }

    void ShipTransitionController::OnDataLoaded()
    {
        Engine::InitModdedBayHulls();
        SettingsMenu::Connect();
        ApplyChosenSettings();
        DockedAirlock::OnDataLoaded();
        if (auto* ui = RE::UI::GetSingleton(); ui) {
            ui->RegisterSink(static_cast<RE::BSTEventSink<RE::MenuOpenCloseEvent>*>(this));
        }
        if (auto* src = RE::SaveLoadEvent::GetEventSource(); src) {
            src->RegisterSink(static_cast<RE::BSTEventSink<RE::SaveLoadEvent>*>(this));
        }
        if (auto* src = RE::GameResetEvent::GetEventSource(); src) {
            src->RegisterSink(static_cast<RE::BSTEventSink<RE::GameResetEvent>*>(this));
        }
        if (auto* src = RE::TESLoadGameEvent::GetEventSource(); src) {
            src->RegisterSink(static_cast<RE::BSTEventSink<RE::TESLoadGameEvent>*>(this));
        }
    }

    RE::BSEventNotifyControl ShipTransitionController::ProcessEvent(
        const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*)
    {
        const auto name = event.menuName.c_str();
        if (!name || name[0] == '\0') {
            return RE::BSEventNotifyControl::kContinue;
        }

        if (event.opening) {
            if (std::strcmp(name, "LoadingMenu") == 0) {
                if (m_positionPlayerInFlight.load(std::memory_order_acquire)) {
                    m_loadMenuOpenedInPos = true;
                } else if (!DockedCrossing::IsPending()) {
                    // An owner other than 0 or this thread means that the mod's frame update may be running at the same time.
                    REX::DEBUG("[Ship] LoadingMenu opened on thread {}, the task queue is being run by {}",
                        ::GetCurrentThreadId(), RE::BSService::TaskQueue::GetDrainOwnerThreadID());
                    // Shut open bay doors before the ship's interior is detached.
                    ShutOpenBaysAtOnce("LoadingMenu opened");
                    (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("LoadingMenu opened");
                }
            } else if (std::strcmp(name, "FaderMenu") == 0) {
                if (m_positionPlayerInFlight.load(std::memory_order_acquire)) {
                    m_faderMenuOpenedInPos = true;
                }
            } else if (std::strcmp(name, "SpaceshipEditorMenu") == 0) {
                ShutOpenBaysAtOnce("SpaceshipEditorMenu opened");
                DockedAirlock::OnShipChanged();
                ShipSubSceneManager::GetSingleton().OnSpaceshipEditorMenuChanged();
                (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("SpaceshipEditorMenu opened");
            } else if (std::strcmp(name, "MainMenu") == 0) {
                ResetRuntimeState("MainMenu opened");
                DockedAirlock::Forget();
            }
        } else {
            if (std::strcmp(name, "SpaceshipEditorMenu") == 0) {
                // Both opening and closing the Ship Builder can replace the ship's doors.
                DockedAirlock::OnShipChanged();
                ShipSubSceneManager::GetSingleton().OnSpaceshipEditorMenuChanged();
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    // Loading a save takes the old world apart on another thread, and the loading screen does not say how far that has got.
    // This comes before it, on the game's own thread.
    RE::BSEventNotifyControl ShipTransitionController::ProcessEvent(
        const RE::SaveLoadEvent& event,
        RE::BSTEventSource<RE::SaveLoadEvent>*)
    {
        if (!IsSaveLoad(event.opType)) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (event.status == RE::SaveLoadEvent::Status::kBegin) {
            // The docked airlock stays as it is. The game can still refuse, and the player may be in the chamber.
            constexpr auto kReason = "save load";
            StepOutOfOpenBay();
            AbandonCrossing(kReason);
            ShutOpenBaysAtOnce(kReason);
            (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded(kReason);
            ResetRuntimeState(kReason);
        } else if (event.status == RE::SaveLoadEvent::Status::kFailed) {
            // For example a quickload without a quicksave. The world is still there, but TESLoadGameEvent does not come.
            BayAirlock::OnLoadEnded();
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    // Quitting to the main menu, the Unity and a new game. Their loading screen only opens once the old world is being taken
    // apart, and this may not come on the game's own thread. So the ship is left to the game.
    RE::BSEventNotifyControl ShipTransitionController::ProcessEvent(
        const RE::GameResetEvent&,
        RE::BSTEventSource<RE::GameResetEvent>*)
    {
        ResetRuntimeState("game reset");
        DockedAirlock::Forget();
        return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl ShipTransitionController::ProcessEvent(
        const RE::TESLoadGameEvent&,
        RE::BSTEventSource<RE::TESLoadGameEvent>*)
    {
        ResetRuntimeState("TESLoadGameEvent");
        DockedAirlock::Forget();
        BayAirlock::OnLoadEnded();
        return RE::BSEventNotifyControl::kContinue;
    }

    void ShipTransitionController::ResetRuntimeState(const char* reason)
    {
        const double nowMs = Engine::NowMs();
        {
            std::scoped_lock lock{ m_stateMutex };
            m_waitingDoor.reset();
            m_walkThrough = WalkThroughSession{};
            m_pendingCrossing.reset();
            m_activeCommit = ActiveCommitContext{};
            m_arrivalDoor = ArrivalDoorWatch{};
            m_deferredAutosave = DeferredTravelAutosaveState{};
            m_suppressedStaleHandleOpenDoorId = 0u;
            m_suppressedStaleHandleOpenUntilMs = 0.0;
            m_bayIsShutAtMs = 0.0;
        }
        m_swappedDoorFormId = 0u;
        m_openUncutBayHullFormId.store(0u, std::memory_order_release);
        m_isUncutBayHullHidden = false;
        OpenedDoors::Forget();
        g_passableRefs.Forget();
        VisualSnap::GetSingleton().RestoreNow(reason ? reason : "reset");
        LightingBlend::Stop();
        ArrivalWaits::Forget();
        CompanionArrival::Forget();
        LadderHatch::Forget();
        BayAirlock::Forget();
        ShipSubSceneManager::GetSingleton().OnWorldTeardown(nowMs, reason ? reason : "reset");
    }

    void ShipTransitionController::OpenUncutBayHull(
        std::uint32_t hullFormId,
        bool          viewedFromInside,
        const char*   reason)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope hull{ Bench::Kind::kHull };
#endif
        if (hullFormId == 0u) {
            return;
        }
        const std::uint32_t prevId = m_openUncutBayHullFormId.load(std::memory_order_acquire);
        if (prevId != 0u && prevId != hullFormId) {
            RestoreUncutBayHull("superseded bay hull");
        }
        auto* const hullRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(hullFormId);
        if (!hullRef) {
            return;
        }
        m_openUncutBayHullFormId.store(hullFormId, std::memory_order_release);
        const bool passable = g_passableRefs.Add(hullRef);
        SetUncutBayHullHidden(viewedFromInside);
        REX::DEBUG("[Ship] Opened uncut bay hull shell 0x{:08X} passable={} hidden={} (reason={})",
            hullFormId, passable, viewedFromInside, reason ? reason : "");
    }

    void ShipTransitionController::SetUncutBayHullHidden(bool hidden)
    {
        if (auto* hullRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(
                m_openUncutBayHullFormId.load(std::memory_order_acquire))) {
            (void)Engine::SetRefVisualHidden(hullRef, hidden);
            m_isUncutBayHullHidden = hidden;
        }
    }

    // The game sometimes shows a hidden model again by itself, and this one is a black wall across the open doorway.
    void ShipTransitionController::KeepUncutBayHullHidden()
    {
        if (m_isUncutBayHullHidden) {
            SetUncutBayHullHidden(true);
        }
    }

    void ShipTransitionController::RestoreUncutBayHull(const char* reason)
    {
        {
            std::scoped_lock lock{ m_stateMutex };
            m_bayIsShutAtMs = 0.0;
        }
        m_isUncutBayHullHidden = false;
        const std::uint32_t id = m_openUncutBayHullFormId.exchange(0u, std::memory_order_acq_rel);
        if (id == 0u) {
            return;
        }
        RestoreHiddenRefById(id, reason);
    }

    void ShipTransitionController::ShutFarSide(std::uint32_t farDoorFormId, bool instant, const char* reason)
    {
        ShutFarDoor(farDoorFormId, instant, reason);
        if (instant) {
            RestoreUncutBayHull(reason);
            return;
        }
        g_passableRefs.Remove(m_openUncutBayHullFormId.load(std::memory_order_acquire));
        std::scoped_lock lock{ m_stateMutex };
        m_bayIsShutAtMs = Engine::NowMs() + kBayShutsMs;
    }

    void ShipTransitionController::ServiceShuttingBay(double nowMs)
    {
        {
            std::scoped_lock lock{ m_stateMutex };
            if (m_bayIsShutAtMs == 0.0 || nowMs < m_bayIsShutAtMs) {
                return;
            }
        }
        RestoreUncutBayHull("the bay has shut");
    }

    namespace
    {
        // Runs once or twice per press on a bay door, so it can afford to say everything the doorway check looked at.
        void LogBayHoldSkip(const Engine::DoorInfo& info, std::string_view reason)
        {
            const auto       inside = Engine::ResolveLinkedDoor(info.linkedDoorHandle);
            const auto       insideBase = inside ? inside->GetBaseObject() : nullptr;
            const auto       insidePos = inside ? inside->GetPosition() : RE::NiPoint3{};
            Engine::DoorInfo back{};
            const bool       hasBack = inside && Engine::InspectDoor(inside.get(), back);
            const auto       yaw = [](const Engine::DoorInfo& door) {
                return door.teleportData ? door.teleportData->rotation.z : 0.0f;
            };
            REX::INFO("[Ship] Bay HOLD_SKIP reason={} door=0x{:08X} base=0x{:08X} at=({:.2f},{:.2f},{:.2f},{:.2f}) landing=({:.2f},{:.2f},{:.2f},{:.2f}) linked=0x{:08X} linkedBase=0x{:08X} linkedCell=0x{:08X} destCell=0x{:08X} linkedAt=({:.2f},{:.2f},{:.2f},{:.2f}) linkedLanding=({:.2f},{:.2f},{:.2f},{:.2f})",
                reason, info.doorFormId, info.baseFormId, info.doorPos.x, info.doorPos.y, info.doorPos.z, info.doorRot.z,
                info.destPos.x, info.destPos.y, info.destPos.z, yaw(info),
                inside ? inside->GetFormID() : 0u, insideBase ? insideBase->GetFormID() : 0u,
                inside && inside->parentCell ? inside->parentCell->GetFormID() : 0u, info.destCellFormId,
                insidePos.x, insidePos.y, insidePos.z, inside ? inside->GetAngle().z : 0.0f,
                back.destPos.x, back.destPos.y, back.destPos.z, hasBack ? yaw(back) : 0.0f);
        }
    }

    BayHoldResult ShipTransitionController::TryEnterBayWalkThroughHold(
        RE::TESObjectREFR*      doorRef,
        const Engine::DoorInfo& info,
        RE::PlayerCharacter*    player,
        double                  nowMs)
    {
        using enum BayHoldResult;

        if (!doorRef || !player || !player->parentCell ||
            !IsOpenableHorizontalShipDoor(info.baseFormId) || !Engine::HasDoorAnimGraph(doorRef)) {
            return kNotApplicable;
        }

        const auto wtCtx = ShipSubSceneManager::GetSingleton().EvaluateWalkThroughForDoor(info, player);
        if (!wtCtx.eligible) {
            if (wtCtx.rejectReason != ShipWalkThroughRejectReason::kDisabledByConfig) {
                LogBayHoldSkip(info, ToString(wtCtx.rejectReason));
            }
            return kNotApplicable;
        }

        const auto paired = Engine::InspectPairedShipDoor(
            info, player->GetPosition(), wtCtx.resolvedWs, wtCtx.shipFormId);
        if (!paired) {
            LogBayHoldSkip(info, "DoorPairGeometry");
            return kNotApplicable;
        }
        if (!CanWalkThroughBay(paired->bayHullKind)) {
            LogBayHoldSkip(info, paired->bayHullKind == HorizontalBayHullKind::kUnknown ? "UnknownBayHull" : "UncutBayInteriorWall");
            return kPassAtOnce;
        }
        const DoorwayFrame& frame = paired->frame;
        const std::uint32_t linkedDoorId = paired->linkedDoorFormId;
        if (g_unopenableDoors.Contains(info.doorFormId) || g_unopenableDoors.Contains(linkedDoorId)) {
            LogBayHoldSkip(info, "LoadedWhileOff");
            return kNotApplicable;
        }
        if (!frame.atSeam) {
            REX::WARN("[Ship] Bay doors 0x{:08X} and 0x{:08X} do not meet on ship 0x{:08X}, so crossing will move the player",
                info.doorFormId, linkedDoorId, wtCtx.shipFormId);
        }
        constexpr auto kReason = "another bay opens";
        ShutOpenDoorsAtOnce(kReason);
        if (!BayAirlock::Holds(info.doorFormId)) {
            BayAirlock::Abort(kReason);
        }

        const auto curState = Engine::GetDoorOpenState(doorRef);
        if (curState == DoorOpenState::kClosed || curState == DoorOpenState::kClosing) {
            if (!Engine::SetDoorOpenAnim(doorRef, true, false)) {
                LogBayHoldSkip(info, "DoorWouldNotOpen");
                return kNotApplicable;
            }
        }

        if (wtCtx.isBoard) {
            if (!ShipSubSceneManager::GetSingleton().PromoteOrPreMountForBayHold(
                    wtCtx.shipHandle, wtCtx.shipFormId, info.destCell)) {
                return kNotApplicable;
            }
        }

        FarDoor farDoor{};
        AdvanceFarDoor(linkedDoorId, farDoor, 0.0);
        OpenUncutBayHull(
            paired->uncutOuterHullFormId,
            !wtCtx.isBoard,
            wtCtx.isBoard ? "ship board OPEN_HOLD" : "ship exit OPEN_HOLD");

        {
            std::scoped_lock lock{ m_stateMutex };
            m_walkThrough = WalkThroughSession{};
            m_walkThrough.active = true;
            m_walkThrough.doorFormId = info.doorFormId;
            m_walkThrough.linkedDoorFormId = linkedDoorId;
            m_walkThrough.farDoor = farDoor;
            m_walkThrough.sourceCellFormId = player->parentCell->GetFormID();
            m_walkThrough.sourceWorldSpaceFormId = GetOutdoorWorldId(*player->parentCell);
            m_walkThrough.destCellFormId = info.destCellFormId;
            m_walkThrough.destWorldSpaceFormId = wtCtx.resolvedWs ? wtCtx.resolvedWs->GetFormID() : info.destWorldSpaceFormId;
            m_walkThrough.shipHandle = wtCtx.shipHandle;
            m_walkThrough.shipFormId = wtCtx.shipFormId;
            m_walkThrough.isBoard = wtCtx.isBoard;
            m_walkThrough.frame = frame;
            m_walkThrough.lastTickMs = nowMs;
            m_walkThrough.elapsedActiveMs = 0.0;
        }

        REX::DEBUG("[Ship] Bay OPEN_HOLD dir={} doorA=0x{:08X} doorB=0x{:08X} ship=0x{:08X} atSeam={} crossAt=({:.2f},{:.2f},{:.2f})",
            wtCtx.isBoard ? "BoardDoor" : "ExitDoor", info.doorFormId, linkedDoorId, wtCtx.shipFormId,
            frame.atSeam, frame.doorAPos.x, frame.doorAPos.y, frame.doorAPos.z);
        return kHeld;
    }

    void ShipTransitionController::OnFrame()
    {
#ifdef OSF_SHIP_PROFILE
        { const Bench::Scope timer{ Bench::Kind::kTimer }; }
        const Bench::Scope frameTime{ Bench::Kind::kFrame };
#endif
        const double nowMs = Engine::NowMs();

        ApplyChosenSettings();
        VisualSnap::GetSingleton().OnFrame();
        ServiceWalkThrough(nowMs);
        ServiceArrivalDoor(nowMs);
        ServiceShuttingBay(nowMs);
        KeepUncutBayHullHidden();
        GiveUpStaleCrossing(nowMs);
        ServiceAirlock(nowMs);
        ServiceWaitingDoor(nowMs);
        LadderHatch::OnFrame(nowMs);
        HatchPrompt::OnFrame();
        OpenedDoors::OnFrame();
        ServiceDeferredTravelAutosave(nowMs);
        if (CompanionArrival::IsWaiting() && !IsInMenuOrLoading() && !LadderHatch::IsPlayerOnTheWay()) {
            CompanionArrival::OnFrame(nowMs);
        }

        DockedAirlock::OnFrame(nowMs);

        // In performance mode the ship goes as soon as the door has shut, but not with companions who are still to come.
        bool walkThroughBusy = LadderHatch::IsOpen() || BayAirlock::IsBusy() || DockedAirlock::IsInUse() ||
                               (CompanionArrival::IsWaiting() && ConfigManager::GetSingleton().Get().ship.performanceMode);
        {
            std::scoped_lock lock{ m_stateMutex };
            // Keep the ship behind the swinging door until the closing animation has finished.
            walkThroughBusy = walkThroughBusy || m_walkThrough.active || m_arrivalDoor.active || m_bayIsShutAtMs != 0.0;
        }
        ShipSubSceneManager::GetSingleton().OnFrame(nowMs, walkThroughBusy);
    }

    void ShipTransitionController::ApplyChosenSettings()
    {
        auto&      config = ConfigManager::GetSingleton();
        const auto current = config.Get();
        const auto chosen = SettingsMenu::WithChoices(current);
        if (chosen == current) {
            return;
        }

        if (DockedAirlock::IsInUse()) {
            return;  // until the player is out of the chamber
        }

        // What is open now would not take the player through any more, and there is no floor behind an open bay door. So it
        // shuts first, as it does for a save.
        if (chosen.enabled != current.enabled || chosen.ship.horizontalBayWalkThrough != current.ship.horizontalBayWalkThrough ||
            chosen.ship.bayAirlock != current.ship.bayAirlock || chosen.ship.ladderHatchClimb != current.ship.ladderHatchClimb) {
            bool isCrossing = false;
            bool isOpen = LadderHatch::IsOpen() || BayAirlock::IsActive();
            {
                std::scoped_lock lock{ m_stateMutex };
                isCrossing = m_pendingCrossing.has_value();
                isOpen = isOpen || m_waitingDoor || m_walkThrough.active || m_arrivalDoor.active;
            }
            if (isCrossing || (isOpen && IsInMenuOrLoading())) {
                return;  // until the player has arrived, or is back in the game
            }
            if (isOpen) {
                constexpr auto kReason = "settings changed";
                StepOutOfOpenBay();
                ShutOpenBaysAtOnce(kReason);
                (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded(kReason);
            }
        }

        config.Set(chosen);
        REX::INFO("[Settings] Chosen in the menu: enabled={} walkThrough={} bayAirlock={} ladderClimb={} autoClimb={} jumpPrompt={} performanceMode={}",
            chosen.enabled, chosen.ship.horizontalBayWalkThrough, chosen.ship.bayAirlock, chosen.ship.ladderHatchClimb,
            chosen.ship.ladderHatchAutoClimb, chosen.ship.ladderHatchJumpPrompt, chosen.ship.performanceMode);
    }

    ShipTransitionController::BayCrossing ShipTransitionController::StartCrossing(
        const RE::PlayerCharacter& player, const RE::NiPoint3& playerPos, const DoorwayFrame& frame)
    {
        const auto arrival = ComputeContinuousArrival(frame, ToVec3(playerPos), player.GetAngleZ());
        return {
            .target = arrival.position,
            .heading = arrival.heading,
            .aimPitch = player.GetAimPitch(),
            .velocity = RotateVelocityXY(ReadWalkingVelocity(&player), frame.deltaYawRad),
            .frame = frame,
            .camSnap = Engine::CaptureThirdPersonCameraSnapshot(),
            .requestedMs = Engine::NowMs(),
        };
    }

    bool ShipTransitionController::GoThroughHatch(const BayCrossing& crossing, RE::TESObjectREFR& hatch, RE::PlayerCharacter& player)
    {
        auto* const openCloseSelf = Engine::GetDoorOpenCloseForm(&hatch);
        if (!openCloseSelf || !player.parentCell) {
            return false;
        }
        const auto cfg = ConfigManager::GetSingleton().Get();
        if (ShouldDeferShipDetachOnExitReturn(cfg.ship, cfg.enabled, !crossing.isBoard, crossing.shipHandle)) {
            ShipSubSceneManager::GetSingleton().ArmDeferExitDetachForReturnBay(
                crossing.shipHandle, crossing.shipFormId, player.parentCell->GetFormID());
        }
        {
            std::scoped_lock lock{ m_stateMutex };
            m_pendingCrossing = crossing;
        }
        m_swappedSkipLoading = false;
        GoThroughDoor(openCloseSelf, &hatch, &player, DoorUse::kCrossing);
        if (!m_swappedSkipLoading) {
            std::scoped_lock lock{ m_stateMutex };
            m_pendingCrossing.reset();
        }
        return m_swappedSkipLoading;
    }

    void ShipTransitionController::ServiceWalkThrough(double nowMs)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope walkTime{ Bench::Kind::kWalk };
#endif
        auto* const main = RE::Main::GetSingleton();
        auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto  cfg = ConfigManager::GetSingleton().Get();
        if (!main || main->quitGame || main->resetGame) {
            g_passableRefs.Forget();
        }

        RE::TESObjectREFR* doorToClose = nullptr;
        bool               closeInstant = false;
        bool               playCloseSfx = false;
        bool               detachShipOnCancel = false;
        bool               holdEnded = false;

        struct
        {
            void*              openCloseSelf{ nullptr };  // set once the player walks through
            RE::TESObjectREFR* doorRef{ nullptr };
        } wayThrough{};

        WalkThroughSession snap{};
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_walkThrough.active) {
                return;
            }
            snap = m_walkThrough;
        }

        const bool shipStillLanded = Engine::IsShipStillLanded(snap.shipFormId);
        const bool playerOnThisSide = IsStillThere(player, snap.sourceWorldSpaceFormId, snap.sourceCellFormId);
        const bool doorIsBarred = IsBarred(snap.doorFormId);

        if (!playerOnThisSide || !shipStillLanded || doorIsBarred) {
            {
                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    detachShipOnCancel = m_walkThrough.isBoard;
                    holdEnded = true;
                    closeInstant = !playerOnThisSide || !shipStillLanded;
                    playCloseSfx = !closeInstant;
                    if (!shipStillLanded || doorIsBarred) {
                        doorToClose = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_walkThrough.doorFormId);
                    }
                    m_walkThrough = WalkThroughSession{};
                }
            }
        } else if (!main->isGameMenuPaused) {
            const double dt = (snap.lastTickMs > 0.0 && nowMs > snap.lastTickMs)
                                  ? (std::min)(nowMs - snap.lastTickMs, 250.0)
                                  : 0.0;
            const double nextElapsedMs = snap.elapsedActiveMs + dt;

            const auto farDoorBefore = snap.farDoor.state;
            AdvanceFarDoor(snap.linkedDoorFormId, snap.farDoor, nextElapsedMs);
            if (snap.farDoor.state != farDoorBefore) {
                bool stillHeld = false;
                {
                    std::scoped_lock lock{ m_stateMutex };
                    stillHeld = m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId;
                    if (stillHeld) {
                        m_walkThrough.farDoor = snap.farDoor;
                    }
                }
                if (!stillHeld) {
                    ShutFarDoor(snap.linkedDoorFormId, true, "bay hold ended");
                    return;
                }
            }

            auto* const        doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(snap.doorFormId);
            auto* const        openCloseSelf = Engine::GetDoorOpenCloseForm(doorRef);
            RE::TESObjectCELL* destination = nullptr;
            const bool inspected = openCloseSelf && !doorRef->IsDisabled() && !doorRef->IsDeleted() &&
                                   Engine::ResolveBayDestination(*doorRef, destination);

            const bool shipSubMounted =
                snap.isBoard && inspected && destination && Engine::CellHasMountedSubScene(destination);
            const bool shipSubPending =
                snap.isBoard && !shipSubMounted && nextElapsedMs < kMaxMountWaitMs &&
                ShipSubSceneManager::GetSingleton().HasManagedSubSceneForCell(snap.destCellFormId);
            const bool destReady =
                inspected && (snap.isBoard ? (shipSubMounted || shipSubPending) : snap.destWorldSpaceFormId != 0u);

            const auto    openState = doorRef ? Engine::GetDoorOpenState(doorRef) : DoorOpenState::kNone;
            const auto    pPos = snap.isBoard ? KeepOnBayFloor(player, snap.frame) : player->GetPosition();
            const auto step = EvaluateWalkThroughStep(
                snap.frame,
                Vec3{ pPos.x, pPos.y, pPos.z },
                openState,
                destReady,
                snap.isBoard ? BaySide::kExterior : BaySide::kInterior);

            if (step.action == WalkThroughAction::kCommit) {
                if (openState == DoorOpenState::kOpen) {
                    OpenedDoors::RememberLook(*doorRef);
                } else {
                    OpenedDoors::RememberSwing(*doorRef);
                }
                auto crossing = StartCrossing(*player, pPos, snap.frame);
                crossing.isBoard = snap.isBoard;
                crossing.doorAFormId = snap.doorFormId;
                crossing.doorBFormId = snap.linkedDoorFormId;
                crossing.sourceWorldSpaceFormId = snap.sourceWorldSpaceFormId;
                crossing.destCellFormId = snap.destCellFormId;
                crossing.shipHandle = snap.shipHandle;
                crossing.shipFormId = snap.shipFormId;

                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    m_pendingCrossing = crossing;
                    wayThrough = { openCloseSelf, doorRef };
                    m_walkThrough = WalkThroughSession{};
                }
            } else if (step.action == WalkThroughAction::kCancelAndCloseDoor ||
                       step.action == WalkThroughAction::kCancelKeepDoorState) {
                if (step.reason == WalkThroughCancelReason::kDestinationNotReady) {
                    REX::WARN("[Ship] Bay closes again, the other side was not ready after {:.0f} ms", nextElapsedMs);
                }
                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    detachShipOnCancel = m_walkThrough.isBoard;
                    holdEnded = true;
                    if (step.action == WalkThroughAction::kCancelAndCloseDoor && doorRef) {
                        doorToClose = doorRef;
                        playCloseSfx = true;
                    }
                    m_walkThrough = WalkThroughSession{};
                }
            } else {
                // The exterior leaf can pin a player in its way to the jamb, and opening it at once can throw them backwards.
                // So it swings through them. Crossing still waits for the seam.
                if (step.action == WalkThroughAction::kClearSwing && !snap.swingHandled &&
                    shipSubMounted && snap.farDoor.state != FarDoor::State::kShut) {
                    snap.swingHandled = true;
                    (void)g_passableRefs.Add(doorRef);
                } else if (snap.swingHandled && openState == DoorOpenState::kOpen &&
                           IsClearOfDoorLeaf(snap.frame, ToVec3(doorRef->GetPosition()), ToVec3(pPos), GetCameraPos(*player))) {
                    // The player backed out. Restore the door so they can press it shut.
                    g_passableRefs.Remove(snap.doorFormId);
                    snap.swingHandled = false;
                }

                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    m_walkThrough.lastTickMs = nowMs;
                    m_walkThrough.elapsedActiveMs = nextElapsedMs;
                    m_walkThrough.swingHandled = snap.swingHandled;
                }
            }
        }

        if (holdEnded) {
            if (doorIsBarred) {
                LogBarredBay(snap.doorFormId);
            }
            ShutFarSide(snap.linkedDoorFormId, closeInstant, "bay walk-through cancel");
            if (!doorToClose) {
                ReleaseOpenDoor(snap.doorFormId);
            }
        }
        if (detachShipOnCancel) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(
                snap.doorFormId, "bay walk-through cancel", true);
        }
        if (doorToClose) {
            if (playerOnThisSide) {
                MoveOutOfDoorway(*player, snap.frame);
            }
            ShutHeldDoor(doorToClose, closeInstant, playCloseSfx);
        }

        if (wayThrough.openCloseSelf) {
            if (ShouldDeferShipDetachOnExitReturn(cfg.ship, cfg.enabled, !snap.isBoard, snap.shipHandle)) {
                ShipSubSceneManager::GetSingleton().ArmDeferExitDetachForReturnBay(
                    snap.shipHandle, snap.shipFormId, snap.sourceCellFormId);
            }
            GoThroughDoor(wayThrough.openCloseSelf, wayThrough.doorRef, player, DoorUse::kCrossing);
        }
    }

    void ShipTransitionController::ShutHeldDoor(RE::TESObjectREFR* door, bool instant, bool playSfx)
    {
        // The game may already be on its way to take the player through a door that is still opening.
        if (Engine::GetDoorOpenState(door) == DoorOpenState::kOpening) {
            (void)Engine::ClearDoorAnimInProgress(door);
            std::scoped_lock lock{ m_stateMutex };
            m_suppressedStaleHandleOpenDoorId = door->GetFormID();
            m_suppressedStaleHandleOpenUntilMs = Engine::NowMs() + 3500.0;
        }
        SnapCloseDoorRef(door, instant, playSfx);
    }

    void ShipTransitionController::AdvanceFarDoor(std::uint32_t doorFormId, FarDoor& farDoor, double elapsedMs)
    {
        constexpr double kSettleMs = 300.0;
        constexpr float  kMovedMeters = 0.05f;
        using enum FarDoor::State;

        if (farDoor.state == kOpen || farDoor.state == kHidden) {
            return;
        }
        auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorFormId);
        if (!door || !door->Get3D(false)) {
            return;  // its cell is still loading
        }
        if (farDoor.state == kShut) {
            farDoor.shutPose = Engine::MeasureDoorPose(*door);
            farDoor.openedMs = elapsedMs;
            farDoor.state = OpenBayDoorAtOnce(*door) ? kOpening : kHidden;
        } else if (elapsedMs - farDoor.openedMs >= kSettleMs) {
            // The game takes it for open either way, but it also has to look open from here.
            const float movedMeters = std::fabs(Engine::MeasureDoorPose(*door) - farDoor.shutPose);
            farDoor.state = movedMeters > kMovedMeters ? kOpen : kHidden;
            if (farDoor.state == kOpen) {
                OpenedDoors::RememberLook(*door);
            }
            REX::DEBUG("[Ship] Bay FAR_DOOR_OPENED doorB=0x{:08X} afterMs={:.0f} movedMeters={:.2f}", doorFormId, elapsedMs, movedMeters);
        }
        if (farDoor.state == kHidden) {
            REX::WARN("[Ship] Bay door 0x{:08X} on the far side does not open, so it is hidden", doorFormId);
            (void)TryHideRefById(doorFormId);
        }
    }

    bool ShipTransitionController::KeepDoorsOpen(const BayCrossing& crossing, bool canBeOpen)
    {
        auto* const doorA = RE::TESForm::LookupByID<RE::TESObjectREFR>(crossing.doorAFormId);
        auto* const doorB = RE::TESForm::LookupByID<RE::TESObjectREFR>(crossing.doorBFormId);

        // The move has shut both. The game shuts the door that somebody leaves by, and it attaches the ship anew, which puts
        // the doors in there back to how they started.
        if (canBeOpen && doorB && !doorB->IsDisabled() && !doorB->IsDeleted() && OpenBayDoorAtOnce(*doorB)) {
            (void)Engine::SetRefVisualHidden(doorB, false);
            if (doorA) {
                (void)OpenBayDoorAtOnce(*doorA);
            }
            return true;
        }
        ShutFarDoor(crossing.doorBFormId, true, "arrival door stays shut");
        SnapCloseDoorRef(doorA, true, false);
        return false;
    }

    void ShipTransitionController::ServiceArrivalDoor(double nowMs)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope arrivalTime{ Bench::Kind::kArrival };
#endif
        auto* const main = RE::Main::GetSingleton();
        auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto  cfg = ConfigManager::GetSingleton().Get();

        ArrivalDoorWatch snap{};
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_arrivalDoor.active) {
                return;
            }
            snap = m_arrivalDoor;
        }

        const bool shipStillLanded = Engine::IsShipStillLanded(snap.shipFormId);
        const bool playerOnThisSide = IsStillThere(player, snap.worldSpaceFormId, snap.cellFormId);
        const bool doorIsBarred = IsBarred(snap.doorFormId);

        RE::TESObjectREFR* doorToClose = nullptr;
        bool               closeInstant = false;
        bool               detachShipOnClose = false;
        bool               allowDemoteOnClose = false;
        bool               watchEnded = false;

        const bool wayBackBoards = snap.isExterior;
        struct
        {
            void*              openCloseSelf{ nullptr };  // set once the player walks back
            RE::TESObjectREFR* doorRef{ nullptr };
            RE::TESObjectCELL* shipCell{ nullptr };  // when boarding
        } wayBack{};

        if (!playerOnThisSide || !shipStillLanded || doorIsBarred) {
            std::scoped_lock lock{ m_stateMutex };
            if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                closeInstant = !playerOnThisSide || !shipStillLanded;
                if (!shipStillLanded || doorIsBarred) {
                    doorToClose = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_arrivalDoor.doorFormId);
                }
                detachShipOnClose = m_arrivalDoor.detachShipSubSceneOnClose;
                allowDemoteOnClose = !closeInstant;
                watchEnded = true;
                m_arrivalDoor = ArrivalDoorWatch{};
            }
        } else if (!main->isGameMenuPaused) {
            const double dt = (snap.lastTickMs > 0.0 && nowMs > snap.lastTickMs)
                                  ? (std::min)(nowMs - snap.lastTickMs, 250.0)
                                  : 0.0;
            const double nextElapsedMs = snap.elapsedActiveMs + dt;
            const auto   pPos = snap.isExterior ? KeepOnBayFloor(player, snap.flippedFrame) : player->GetPosition();

            if (snap.isExterior) {
                SetUncutBayHullHidden(IsBehindOuterWall(snap.flippedFrame, GetCameraPos(*player)));
            }

            auto* const doorBRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(snap.doorFormId);
            // Being solid again is also what lets the player press it shut.
            if (doorBRef &&
                IsClearOfDoorLeaf(snap.flippedFrame, ToVec3(doorBRef->GetPosition()), ToVec3(pPos), GetCameraPos(*player))) {
                g_passableRefs.Remove(snap.doorFormId);
            }

            // 1. Bidirectional walk-through: walking back across an open arrival Door B commits seamlessly!
            // In a conversation it still has to commit, and GoThroughDoor then leaves the door to the game's own loading
            // screen. Without that nothing takes the player, and there is no floor behind the doorway.
            if (doorBRef && !doorBRef->IsDisabled() && !doorBRef->IsDeleted() &&
                snap.flippedFrame.valid &&
                cfg.enabled && cfg.ship.landedEnabled && cfg.ship.horizontalBayWalkThrough &&
                !player->IsDead()) {
                RE::TESObjectCELL* destination = nullptr;
                const bool inspected = Engine::ResolveBayDestination(*doorBRef, destination);
                const bool destReady =
                    inspected &&
                    (wayBackBoards
                         ? (destination && Engine::CellHasMountedSubScene(destination))
                         : (snap.partnerWorldSpaceFormId != 0u));

                const auto openState = Engine::GetDoorOpenState(doorBRef);
                const auto ret = EvaluateArrivalDoorReturnWalk(
                    snap.flippedFrame,
                    Vec3{ pPos.x, pPos.y, pPos.z },
                    openState,
                    destReady,
                    nextElapsedMs,
                    snap.returnWalkArmed);

                if (ret.commit) {
                    if (auto* const openCloseSelf = Engine::GetDoorOpenCloseForm(doorBRef); openCloseSelf) {
                        // Known already, unless the player slipped through while that one still opened. It may still do so.
                        for (const auto doorId : { snap.doorFormId, snap.partnerDoorFormId }) {
                            if (auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorId)) {
                                OpenedDoors::RememberLook(*door);
                            }
                        }
                        auto crossing = StartCrossing(*player, pPos, snap.flippedFrame);
                        crossing.isBoard = wayBackBoards;
                        crossing.doorAFormId = snap.doorFormId;
                        crossing.doorBFormId = snap.partnerDoorFormId;
                        crossing.sourceWorldSpaceFormId = snap.worldSpaceFormId;
                        crossing.destCellFormId = wayBackBoards && destination ? destination->GetFormID() : 0u;
                        crossing.shipHandle = snap.shipHandle;
                        crossing.shipFormId = snap.shipFormId;

                        std::scoped_lock lock{ m_stateMutex };
                        if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                            m_pendingCrossing = crossing;
                            wayBack = { openCloseSelf, doorBRef, wayBackBoards ? destination : nullptr };
                            m_arrivalDoor = ArrivalDoorWatch{};
                        }
                    }
                } else {
                    std::scoped_lock lock{ m_stateMutex };
                    if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                        m_arrivalDoor.returnWalkArmed = ret.armed;
                    }
                }
            }

            // 2. Otherwise check keep-open / walk-away auto-close.
            if (!wayBack.openCloseSelf) {
                const auto isClear = [&](const Vec3& pos) {
                    return doorBRef && IsClearOfDoorLeaf(snap.flippedFrame, ToVec3(doorBRef->GetPosition()), pos, pos);
                };
                if (ShouldAutoCloseArrivalDoor(
                        snap.doorPos,
                        Vec3{ pPos.x, pPos.y, pPos.z },
                        nextElapsedMs,
                        snap.isExterior ? BaySide::kExterior : BaySide::kInterior) ||
                    ((BayAirlock::IsSealed() || cfg.ship.performanceMode) &&
                        ShouldShutBehindPlayer(isClear(ToVec3(pPos)), isClear(GetCameraPos(*player)), nextElapsedMs))) {
                    std::scoped_lock lock{ m_stateMutex };
                    if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                        doorToClose = doorBRef;
                        detachShipOnClose = m_arrivalDoor.detachShipSubSceneOnClose;
                        allowDemoteOnClose = true;
                        watchEnded = true;
                        m_arrivalDoor = ArrivalDoorWatch{};
                    }
                } else {
                    std::scoped_lock lock{ m_stateMutex };
                    if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                        m_arrivalDoor.lastTickMs = nowMs;
                        m_arrivalDoor.elapsedActiveMs = nextElapsedMs;
                    }
                }
            }
        }

        if (wayBack.openCloseSelf) {
            const bool readyToFire =
                !wayBack.shipCell ||
                ShipSubSceneManager::GetSingleton().PromoteOrPreMountForBayHold(snap.shipHandle, snap.shipFormId, wayBack.shipCell);
            if (readyToFire) {
                if (ShouldDeferShipDetachOnExitReturn(cfg.ship, cfg.enabled, !wayBackBoards, snap.shipHandle)) {
                    ShipSubSceneManager::GetSingleton().ArmDeferExitDetachForReturnBay(
                        snap.shipHandle, snap.shipFormId, snap.cellFormId);
                }
                REX::DEBUG("[Ship] Bay REVERSE_WALK_THROUGH dir={} doorB=0x{:08X} -> doorA=0x{:08X}",
                    wayBackBoards ? "BoardDoor" : "ExitDoor", snap.doorFormId, snap.partnerDoorFormId);
                m_swappedSkipLoading = false;
                GoThroughDoor(wayBack.openCloseSelf, wayBack.doorRef, player, DoorUse::kCrossing);
            }
            if (!readyToFire || !m_swappedSkipLoading) {
                AbandonCrossing("reverse arrival commit rejected");
            }
            return;
        }

        if (watchEnded) {
            if (doorIsBarred) {
                LogBarredBay(snap.doorFormId);
            }
            ShutFarSide(snap.partnerDoorFormId, closeInstant, "arrival Door B auto-close");
            ReleaseOpenDoor(snap.doorFormId);
        }
        if (doorToClose) {
            if (playerOnThisSide) {
                MoveOutOfDoorway(*player, snap.flippedFrame);
            }
            SnapCloseDoorRef(doorToClose, closeInstant, !closeInstant);
        }
        if (detachShipOnClose) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(
                snap.doorFormId, "return bay Door B auto-close", allowDemoteOnClose);
        }
    }

    void ShipTransitionController::AbandonCrossing(const char* reason)
    {
        std::optional<BayCrossing> crossing;
        {
            std::scoped_lock lock{ m_stateMutex };
            crossing = std::exchange(m_pendingCrossing, std::nullopt);
        }
        if (!crossing) {
            return;
        }
        if (crossing->hatchLanding) {
            LadderHatch::OnCrossingAbandoned();
            return;
        }
        ShutFarSide(crossing->doorBFormId, false, reason);
        if (crossing->isBoard) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(crossing->doorAFormId, reason, true);
        }
        SnapCloseDoorRef(RE::TESForm::LookupByID<RE::TESObjectREFR>(crossing->doorAFormId), false, true);
    }

    void ShipTransitionController::GiveUpStaleCrossing(double nowMs)
    {
        DoorwayFrame frame{};  // stays empty for a ladder hatch, which moves the player out of the way itself
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_pendingCrossing || !IsMoveRequestStale(nowMs - m_pendingCrossing->requestedMs)) {
                return;
            }
            if (!m_pendingCrossing->hatchLanding) {
                frame = m_pendingCrossing->frame;
            }
        }
        REX::WARN("[Ship] Bay CROSSING_GIVEN_UP, the game never moved the player");
        if (auto* const player = RE::PlayerCharacter::GetSingleton()) {
            MoveOutOfDoorway(*player, frame);
        }
        AbandonCrossing("the game never moved the player");
    }

    bool ShipTransitionController::IsInMenuOrLoading() const
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope menuTime{ Bench::Kind::kMenu };
#endif
        const auto* const main = RE::Main::GetSingleton();
        return !main || main->quitGame || main->resetGame || main->isGameMenuPaused ||
               Engine::ReadGlobalLoadingScreenActive() != 0u ||
               m_positionPlayerInFlight.load(std::memory_order_acquire) ||
               Engine::IsMenuOpen(Engine::Menu::kLoading) || Engine::IsMenuOpen(Engine::Menu::kFader) ||
               Engine::IsMenuOpen(Engine::Menu::kMain);
    }

    void ShipTransitionController::ServiceDeferredTravelAutosave(double nowMs)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope saveTime{ Bench::Kind::kAutosave };
#endif
        // Most updates have nothing to defer. Never hold the mutex across UI or player queries.
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_deferredAutosave.pending) {
#ifdef OSF_SHIP_PROFILE
                Bench::Record({ Bench::Now(), 0, Bench::Kind::kSaveIdle });
#endif
                return;
            }
        }
        const auto* const player = RE::PlayerCharacter::GetSingleton();
        const bool        inMenuOrLoading = IsInMenuOrLoading();
        const bool        playerDead = (!player || player->IsDead());
        const auto        playerPos = player ? player->GetPosition() : RE::NiPoint3{};
        const bool        hatchOpen = LadderHatch::IsOpen();
        const bool        airlockActive = BayAirlock::IsActive();
        const bool        playerInHatch = LadderHatch::IsPlayerOnTheWay();
        const bool        playerInDockedAirlock = DockedAirlock::IsPlayerInside();

        {
            std::scoped_lock lock{ m_stateMutex };
            const bool doorwayActive =
                m_waitingDoor || m_walkThrough.active || m_arrivalDoor.active || hatchOpen || airlockActive || playerInDockedAirlock ||
                nowMs < m_bayIsShutAtMs;
            const bool playerInDoorway = playerInHatch || playerInDockedAirlock || IsInBayDoorway(GetOpenBayFrameLocked(), ToVec3(playerPos));
            if (!m_deferredAutosave.IsFlushDue(nowMs, doorwayActive, playerInDoorway, inMenuOrLoading, playerDead)) {
                return;
            }
        }

        const bool isSavingAllowed = Engine::IsSavingAllowed();
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_deferredAutosave.TryBeginFlush(isSavingAllowed)) {
                return;
            }
        }
        (void)Engine::QueueSaveLoadManagerAutosave(3u);
        REX::DEBUG("[SaveDefer] Flushed deferred bSaveOnTravel autosave");
    }

    DoorwayFrame ShipTransitionController::GetOpenBayFrameLocked() const
    {
        return m_walkThrough.active ? m_walkThrough.frame : m_arrivalDoor.active ? m_arrivalDoor.flippedFrame : DoorwayFrame{};
    }

    void ShipTransitionController::StepOutOfOpenBay()
    {
        DoorwayFrame frame{};
        {
            std::scoped_lock lock{ m_stateMutex };
            frame = GetOpenBayFrameLocked();
        }
        if (auto* const player = RE::PlayerCharacter::GetSingleton()) {
            MoveOutOfDoorway(*player, frame);
        }
    }

    bool ShipTransitionController::PrepareBay(RE::TESObjectREFR& door, RE::PlayerCharacter& player)
    {
        const std::uint32_t doorId = door.GetFormID();
        const auto          state = Engine::GetDoorOpenState(&door);
        if (BayAirlock::IsRampRising(doorId)) {
            return true;
        }
        Engine::DoorInfo info{};
        // LadderHatch has had its turn with a hatch, so the game takes the player straight through this one.
        if (state != DoorOpenState::kClosed || !Engine::InspectDoor(&door, info) || info.isBarred ||
            IsLandingHatch(info.baseFormId)) {
            return false;
        }
        if (IsWaitingForShip(doorId)) {
            return true;
        }
        auto&      ships = ShipSubSceneManager::GetSingleton();
        const auto walk = ships.EvaluateWalkThroughForDoor(info, &player);
        const auto linkedDoor = Engine::ResolveLinkedDoor(info.linkedDoorHandle);
        if (!walk.eligible || !linkedDoor || g_unopenableDoors.Contains(doorId) ||
            g_unopenableDoors.Contains(linkedDoor->GetFormID())) {
            return false;
        }
        const auto ramp = ConfigManager::GetSingleton().Get().ship.bayAirlock ?
                              BayAirlock::FindUsableRamp(walk.isBoard ? door : *linkedDoor,
                                  Engine::ResolveLinkedDoor(walk.shipHandle).get(), walk.isBoard) :
                              std::nullopt;
        if (!ramp && !(walk.isBoard && MustWaitForShip(info.destCellFormId))) {
            return false;
        }
        // The interior gets the time that the ramp takes to load.
        if (walk.isBoard && !ships.PromoteOrPreMountForBayHold(walk.shipHandle, walk.shipFormId, info.destCell)) {
            return false;
        }
        if (!ramp) {
            return WaitForShip(doorId, info.destCellFormId);
        }
        BayAirlock::Start({ .doorId = doorId,
                              .otherDoorId = linkedDoor->GetFormID(),
                              .shipId = walk.shipFormId,
                              .shipCellId = info.destCellFormId,
                              .isBoarding = walk.isBoard },
            *ramp);
        return true;
    }

    bool ShipTransitionController::MustWaitForShip(std::uint32_t shipCellId) const
    {
        return !m_isUsingWaitingDoor &&
               !Engine::CellHasMountedSubScene(RE::TESForm::LookupByID<RE::TESObjectCELL>(shipCellId));
    }

    bool ShipTransitionController::WaitForShip(std::uint32_t doorId, std::uint32_t shipCellId)
    {
        if (!MustWaitForShip(shipCellId)) {
            return false;
        }
        REX::DEBUG("[Ship] Door 0x{:08X} waits for the ship to load", doorId);
        std::scoped_lock lock{ m_stateMutex };
        m_waitingDoor = WaitingDoor{ .doorFormId = doorId, .shipCellFormId = shipCellId, .lastTickMs = Engine::NowMs() };
        return true;
    }

    bool ShipTransitionController::IsWaitingForShip(std::uint32_t doorId) const
    {
        std::scoped_lock lock{ m_stateMutex };
        return m_waitingDoor && m_waitingDoor->doorFormId == doorId && m_waitingDoor->boarding.IsWaiting();
    }

    void ShipTransitionController::ServiceWaitingDoor(double nowMs)
    {
        using enum DelayedBoarding::Action;
        constexpr double kLongestFrameMs = 250.0;  // menus do not count

        std::optional<WaitingDoor> waiting;
        {
            std::scoped_lock lock{ m_stateMutex };
            waiting = m_waitingDoor;
        }
        if (!waiting || IsInMenuOrLoading()) {
            return;
        }

        auto* const player = RE::PlayerCharacter::GetSingleton();
        auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(waiting->doorFormId);
        const DelayedBoarding::Input input{
            .isShipLoaded = Engine::CellHasMountedSubScene(RE::TESForm::LookupByID<RE::TESObjectCELL>(waiting->shipCellFormId)),
            .isPlayerThere = player && door && !player->IsDead() && player->parentCell && !player->parentCell->IsInterior() &&
                             player->GetPosition().GetDistance(door->GetPosition()) < BayCloseDistance(BaySide::kExterior),
            .isBayOpen = IsWalkInBayOpen() || LadderHatch::IsOpen() || BayAirlock::IsBusy(),
            .dtMs = std::clamp(nowMs - waiting->lastTickMs, 0.0, kLongestFrameMs),
        };
        auto action = kNone;
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_waitingDoor) {
                return;  // a load has just begun
            }
            m_waitingDoor->lastTickMs = nowMs;
            action = m_waitingDoor->boarding.Update(input);
            if (action == kLeaveShip || action == kUnloadShip) {
                m_waitingDoor.reset();
            }
        }

        if (action == kUseDoor) {
            if (!input.isShipLoaded) {
                REX::WARN("[Ship] The ship behind door 0x{:08X} takes long to load, so the door does not wait for it", waiting->doorFormId);
            }
            m_isUsingWaitingDoor = true;
            const bool isUsed = Engine::UseAsPlayer(*player, *door);
            m_isUsingWaitingDoor = false;
            REX::DEBUG("[Ship] Door 0x{:08X} is used after the wait: {}", waiting->doorFormId, isUsed);
        } else if (action == kUnloadShip) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(waiting->doorFormId, "nobody boards", true);
        }
    }

    void ShipTransitionController::ServiceAirlock(double nowMs)
    {
        bool isBayInUse = false;
        {
            std::scoped_lock lock{ m_stateMutex };
            isBayInUse = m_walkThrough.active || m_pendingCrossing || m_activeCommit.active || m_arrivalDoor.active ||
                         m_bayIsShutAtMs != 0.0;
        }
        const auto [action, passage] = BayAirlock::OnFrame(nowMs, isBayInUse);
        if (action == AirlockCycle::Action::kNone) {
            return;
        }

        auto* const player = RE::PlayerCharacter::GetSingleton();
        auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(passage.doorId);
        if (action == AirlockCycle::Action::kOpenDoor && player && door && !Engine::IsDoorBarred(*door)) {
            const auto base = door->GetBaseObject();
            if (base && IsLandingHatch(base->GetFormID())) {
                if (LadderHatch::OpenInAirlock(*door, *player)) {
                    return;
                }
            } else {
                // The rest of what the game does when the player uses the door. A door that leads elsewhere has no sound of its
                // own: the game plays it on the player, who may be on the other side before it ends.
                Engine::SetOpenState(*door, true, player);
                Engine::PlayDoorOpenSound(door, player);
                if (HoldOpeningDoor(*door, *player)) {
                    return;
                }
            }
        }
        if (passage.isBoarding) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(passage.doorId, "the airlock stays shut", true);
        }
    }

    void ShipTransitionController::ShutOpenBaysAtOnce(const char* reason)
    {
        ShutOpenDoorsAtOnce(reason);
        BayAirlock::Abort(reason);
    }

    void ShipTransitionController::ShutOpenDoorsAtOnce(const char* reason)
    {
        RE::TESObjectREFR* doorA = nullptr;
        RE::TESObjectREFR* doorB = nullptr;
        std::uint32_t      farDoorOfA = 0u;
        std::uint32_t      farDoorOfB = 0u;
        {
            std::scoped_lock lock{ m_stateMutex };
            m_waitingDoor.reset();
            if (m_walkThrough.active) {
                doorA = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_walkThrough.doorFormId);
                farDoorOfA = m_walkThrough.linkedDoorFormId;
                m_walkThrough = WalkThroughSession{};
            }
            if (m_arrivalDoor.active) {
                doorB = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_arrivalDoor.doorFormId);
                farDoorOfB = m_arrivalDoor.partnerDoorFormId;
                m_arrivalDoor = ArrivalDoorWatch{};
            }
            m_deferredAutosave.flushingNow = false;
        }
        ShutFarDoor(farDoorOfA, true, reason);
        ShutFarDoor(farDoorOfB, true, reason);
        RestoreUncutBayHull(reason);
        SnapCloseDoorRef(doorA, true, false);
        SnapCloseDoorRef(doorB, true, false);
        LadderHatch::SnapShut(reason);
    }

    // A struct inside the class, so that the hooks can use its private state.
    struct ShipTransitionController::Hooks
    {
        [[nodiscard]] static OpenBayDoors GetOpenBayDoorsLocked(const ShipTransitionController& ctrl)
        {
            using enum OpenBayDoors::Phase;
            if (const auto& walk = ctrl.m_walkThrough; walk.active) {
                return { walk.doorFormId, walk.linkedDoorFormId, kBeforeCrossing };
            }
            if (const auto& arrival = ctrl.m_arrivalDoor; arrival.active) {
                return { arrival.doorFormId, arrival.partnerDoorFormId, kAfterCrossing };
            }
            if (const auto& pending = ctrl.m_pendingCrossing; pending && !pending->hatchLanding) {
                return { pending->doorAFormId, pending->doorBFormId, kCrossing };
            }
            if (const auto& move = ctrl.m_activeCommit; move.active && !move.crossing.hatchLanding) {
                return { move.crossing.doorAFormId, move.crossing.doorBFormId, kCrossing };
            }
            return {};
        }

        [[nodiscard]] static OpenBayDoors GetOpenBayDoors()
        {
            const auto&      ctrl = GetSingleton();
            std::scoped_lock lock{ ctrl.m_stateMutex };
            return GetOpenBayDoorsLocked(ctrl);
        }

        // Only this mod loads both sides of a bay at once.
        [[nodiscard]] static bool IsAcrossTheBay(const RE::TESObjectREFR& door, const RE::TESObjectREFR& other)
        {
            const auto base = door.GetBaseObject();
            return base && IsOpenableHorizontalShipDoor(base->GetFormID()) && door.parentCell && other.parentCell &&
                   door.parentCell->IsInterior() != other.parentCell->IsInterior();
        }

        // Using a door opens or shuts it before the game moves anyone but the player. That would shut a bay that the plugin
        // holds open, on either side. Across from the player it would open a door that can unload before it shuts again, and
        // that then stays open. The game does not look at the door again after this, so it moves them all the same.
        struct ToggleUsedDoor
        {
            static void Modified(RE::TESObjectREFR* door, RE::TESObjectREFR* activator)
            {
                const auto* const player = RE::PlayerCharacter::GetSingleton();
                const bool        isByOthers = activator && activator != player;
                const auto        doorId = door->GetFormID();
                if (!isByOthers || (!GetOpenBayDoors().HeldForOthers(doorId) && !LadderHatch::Holds(doorId) && !BayAirlock::Holds(doorId) &&
                                       !(player && IsAcrossTheBay(*door, *player)))) {
                    Original(door, activator);
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::DoorActivate), Engine::Offsets::kDoorActivateSetOpenStateCall, Modified };
        };

        // Once the player has used a door that leads elsewhere, the game takes the use key away from them until it has moved them
        // there, or for seven seconds. A bay moves nobody until they walk or climb through it, and its prompts need the key.
        struct LockAfterDoorUse
        {
            static inline std::atomic<bool> isBayUsed{ false };  // by the press that the game is dealing with

            static void Modified(RE::TESObjectREFR* player, const char* name, RE::USER_EVENT_FLAG controls)
            {
                if (!isBayUsed.exchange(false)) {
                    Original(player, name, controls);
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::Player_ActivateRef), Engine::Offsets::kPlayerActivateRefLockCall, Modified };
        };

        struct DoorActivate
        {
            [[nodiscard]] static bool UseOpenBay(ShipTransitionController& ctrl, RE::TESObjectREFR& door, Vec3 playerPos)
            {
                const auto   doorId = door.GetFormID();
                OpenBayDoors doors{};
                bool         detachShip = false;
                {
                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    doors = GetOpenBayDoorsLocked(ctrl);
                    const auto press = doors.PlayerPress(doorId, ctrl.GetOpenBayFrameLocked(), playerPos);
                    if (press == BayDoorPress::kOtherDoor) {
                        if (ctrl.m_suppressedStaleHandleOpenDoorId == doorId) {
                            ctrl.m_suppressedStaleHandleOpenDoorId = 0u;
                            ctrl.m_suppressedStaleHandleOpenUntilMs = 0.0;
                        }
                        return false;
                    }
                    if (press == BayDoorPress::kKeepOpen) {
                        // Restoring collision or unloading the ship here can trap the player between the doors.
                        return true;
                    }
                    if (doors.phase == OpenBayDoors::Phase::kBeforeCrossing) {
                        detachShip = ctrl.m_walkThrough.isBoard;
                        ctrl.m_walkThrough = {};
                    } else {
                        detachShip = ctrl.m_arrivalDoor.detachShipSubSceneOnClose;
                        ctrl.m_arrivalDoor = {};
                    }
                }

                const bool  beforeCrossing = doors.phase == OpenBayDoors::Phase::kBeforeCrossing;
                const char* why = beforeCrossing ? "player re-pressed bay Door A" : "player re-pressed bay Door B";
                ctrl.ShutFarSide(doors.farDoor, false, why);
                if (detachShip) {
                    (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(doorId, why, true);
                }
                if (beforeCrossing) {
                    ctrl.ShutHeldDoor(&door, false, true);
                } else {
                    SnapCloseDoorRef(&door, false, true);
                }
                return true;
            }

            static bool Modified(void* doorBase, Engine::DoorActivateParamsView* params)
            {
                auto& ctrl = GetSingleton();
                auto* player = RE::PlayerCharacter::GetSingleton();
                auto* doorRef = params ? params->doorRef : nullptr;
                auto* activator = params ? params->activator : nullptr;

                switch (doorRef && activator ? DockedAirlock::OnDoorUse(*doorRef, *activator) : AirlockDoorAnswer::kUse) {
                case AirlockDoorAnswer::kUse:
                    break;
                case AirlockDoorAnswer::kWait:
                    return true;  // or the game would play its sound for doors that cannot be used
                case AirlockDoorAnswer::kRefuse:
                    return false;
                }

                // 1. Let others through a bay that is held open, except those who come along with the player.
                if (doorRef && activator && player && activator != player) {
                    const std::uint32_t doorId = doorRef->GetFormID();
                    const auto* const   actor = activator->As<RE::Actor>();
                    const bool          isCompanion = actor && Engine::IsCompanion(*actor);
                    // Companions in the bay also use its inside door, as if it were in their way.
                    if (actor && IsAcrossTheBay(*doorRef, *actor)) {
                        REX::DEBUG("[Ship] 0x{:08X} cannot use bay door 0x{:08X} from the other side", actor->GetFormID(), doorId);
                        return false;
                    }
                    if (const auto doors = GetOpenBayDoors(); doors.HeldForOthers(doorId)) {
                        const bool isUsed = CanOthersPassOpenBay(doors, doorId, actor != nullptr, isCompanion) && Original(doorBase, params);
                        REX::DEBUG("[Ship] 0x{:08X} uses the open bay door 0x{:08X}: {}", activator->GetFormID(), doorId, isUsed);
                        return isUsed;
                    }
                    if (LadderHatch::Holds(doorId)) {
                        const bool isUsed = LadderHatch::CanOthersPass(doorId, *activator) && Original(doorBase, params);
                        REX::DEBUG("[Ladder] 0x{:08X} uses the open hatch 0x{:08X}: {}", activator->GetFormID(), doorId, isUsed);
                        return isUsed;
                    }
                    if (isCompanion && BayAirlock::Holds(doorId)) {
                        REX::DEBUG("[Airlock] 0x{:08X} waits for the player at door 0x{:08X}", actor->GetFormID(), doorId);
                        return false;
                    }
                }

                // 2. Handle ladder bays and presses on either door of an open walk-in bay.
                if (doorRef && player && activator == player) {
                    LockAfterDoorUse::isBayUsed = false;
                    if (LadderHatch::TryUse(*doorRef, *player) || UseOpenBay(ctrl, *doorRef, ToVec3(player->GetPosition())) ||
                        ctrl.PrepareBay(*doorRef, *player)) {
                        // On the way to the ladder the player has to leave the view alone. The end of the climb unlocks it all.
                        LockAfterDoorUse::isBayUsed = !LadderClimb::IsRequested();
                        return true;
                    }
                }

                const bool activated = Original(doorBase, params);

                // 3. Hold walk-in bay doors as soon as Activate starts opening them.
                if (activated && doorRef && player && activator == player) {
                    LockAfterDoorUse::isBayUsed =
                        ctrl.HoldOpeningDoor(*doorRef, *player) && GetOpenBayDoors().Contains(doorRef->GetFormID());
                }

                return activated;
            }

            static inline REL::THookVFT Original{ RE::VTABLE::TESObjectDOOR[11], Engine::Offsets::kDoorActivateVtableSlot, Modified };
        };

        struct DoorHandleOpen
        {
            static void Modified(void* self, RE::TESObjectREFR* doorRef, RE::TESObjectREFR* activator)
            {
                auto& ctrl = GetSingleton();
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!doorRef || !player || activator != player || DockedAirlock::IsAirlockDoor(doorRef->GetFormID())) {
                    Original(self, doorRef, activator);
                    return;
                }

                // Suppress stale async HandleOpen callbacks from an open door we already cancelled or are holding open.
                {
                    const std::uint32_t doorId = doorRef->GetFormID();
                    if (LadderHatch::Holds(doorId)) {
                        return;
                    }
                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    if (GetOpenBayDoorsLocked(ctrl).Contains(doorId)) {
                        return;
                    }
                    if (ctrl.m_suppressedStaleHandleOpenDoorId == doorId && Engine::NowMs() < ctrl.m_suppressedStaleHandleOpenUntilMs) {
                        ctrl.m_suppressedStaleHandleOpenDoorId = 0u;
                        ctrl.m_suppressedStaleHandleOpenUntilMs = 0.0;
                        return;
                    }
                }

                ctrl.GoThroughDoor(self, doorRef, player, DoorUse::kHandleOpen);
            }

            static inline REL::THookVFT Original{ RE::VTABLE::TESObjectDOOR[0], Engine::Offsets::kDoorHandleOpenVtableSlot, Modified };
        };

        struct AnimGraphInstantiate
        {
            static bool Modified(void* comp, void* holder, void* outGraphPtr, void* outGraphPath, void* cachedHandles)
            {
                struct IAnimGraphComponentView
                {
                    std::uintptr_t    vtable{ 0 };
                    RE::BSFixedString graphPath;
                    RE::BSFixedString rigPath;
                    RE::BSFixedString animDir;
                    RE::BSFixedString unk20;
                    void*             unk28{ nullptr };
                    std::uint8_t      unk30{ 0 };
                    std::uint8_t      pad31[7]{};
                };
                static_assert(sizeof(IAnimGraphComponentView) == 0x38);

                if (comp && holder) {
                    const auto* src = reinterpret_cast<const IAnimGraphComponentView*>(comp);
                    const char* pathStr = src->graphPath.c_str();
                    const char* redirected = (pathStr && pathStr[0] != '\0') ? ResolveRedirectedShipDoorGraphPath(pathStr) : nullptr;
                    if (redirected != nullptr) {
                        const auto        holderVtbl = *reinterpret_cast<const std::uintptr_t*>(holder);
                        static const auto kRefrHolderVtbl = REL::ID(Engine::IDs::RefrAnimGraphHolderVtable).address();
                        if (holderVtbl == kRefrHolderVtbl) {
                            const auto  cfg = ConfigManager::GetSingleton().Get();
                            auto*       doorRef = reinterpret_cast<RE::TESObjectREFR*>(
                                reinterpret_cast<std::uintptr_t>(holder) - Engine::Offsets::kRefrAnimGraphHolderOffset);
                            const auto  base = doorRef->GetBaseObject();
                            const auto  baseId = base ? base->GetFormID() : 0u;
                            const bool  redirects = ShouldRedirectShipDoorAnimGraph(baseId, cfg.enabled, cfg.ship.landedEnabled);
                            if (IsOpenableHorizontalShipDoor(baseId)) {
                                g_unopenableDoors.Set(doorRef->GetFormID(), !redirects);
                            }
                            if (redirects) {
                                IAnimGraphComponentView copy = *src;
                                copy.graphPath = RE::BSFixedString{ redirected };
                                return Original(&copy, holder, outGraphPtr, outGraphPath, cachedHandles);
                            }
                        }
                    }
                }
                return Original(comp, holder, outGraphPtr, outGraphPath, cachedHandles);
            }

            static inline REL::THookVFT Original{ RE::VTABLE::BGSAnimationGraphComponent[0], Engine::Offsets::kAnimGraphCompInstantiateVtableSlot, Modified };
        };

        struct SwapTeleportRequest
        {
            static void Modified(void* playerSlot, Engine::TeleportRequestView* localReq)
            {
                auto& ctrl = GetSingleton();

                if (localReq) {
                    std::uint32_t scopedDockedDoorId = 0u;
                    const bool    scopedDocked = ShipSubSceneManager::GetSingleton().IsScopedDockedCockpitActive(scopedDockedDoorId);
                    const bool    anyScopedNoFade = ctrl.m_inScopedNoFadeActivation || scopedDocked;

                    if (anyScopedNoFade && localReq->skipLoadingScreen != 0u) {
                        localReq->allowTravelAutosave = 1u;
                    }

                    // Someone who walks through a bay carries on from where they are.
                    if (ctrl.m_inScopedNoFadeActivation && localReq->skipLoadingScreen != 0u) {
                        std::scoped_lock lock{ ctrl.m_stateMutex };
                        if (const auto& crossing = ctrl.m_pendingCrossing;
                            crossing && (localReq->sourceDoorRef == nullptr ||
                                         localReq->sourceDoorRef->GetFormID() == crossing->doorAFormId)) {
                            localReq->position = ToNiPoint3(crossing->target);
                            // Only the heading: the game would lean the body by the pitch as well as look there, so the view
                            // would tip twice as far. MoveIntSetAimPitch keeps them looking where they did.
                            localReq->rotation = RE::NiPoint3{ 0.0f, 0.0f, crossing->heading };
                            // The game would play it even though the door they come out of stays open.
                            localReq->playCloseSound = nullptr;
                        }
                    }

                    ctrl.m_swappedDoorFormId = localReq->sourceDoorRef ? localReq->sourceDoorRef->GetFormID() : scopedDockedDoorId;
                    ctrl.m_swappedSkipLoading = (localReq->skipLoadingScreen != 0u);
                }

                Original(playerSlot, localReq);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::DoorTeleport), Engine::Offsets::kDoorTeleportSwapCall, Modified };
        };

        struct MainWaitPumpMessages
        {
            static void Modified()
            {
                Original();

                auto& ctrl = GetSingleton();
                if (!ctrl.m_positionPlayerInFlight.load(std::memory_order_acquire)) {
                    return;
                }
                const bool pumpAllowed =
                    (Engine::ReadGlobalLoadingScreenActive() == 0u) ||
                    ctrl.m_syncShipPackInActive.load(std::memory_order_acquire);
                if (!pumpAllowed || !Engine::IsSyncStreamingFlushWaiting()) {
                    return;
                }
                const double nowMs = Engine::NowMs();
                if ((nowMs - ctrl.m_lastRenderPumpMs) < 1.0) {
                    return;
                }
                if (Engine::PumpCreationRendererEmptyFrame()) {
                    ctrl.m_lastRenderPumpMs = Engine::NowMs();
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MainUpdate), Engine::Offsets::kMainUpdateWaitPumpCall, Modified };
        };

        struct MainUpdateStartLoadingScreen
        {
            static void Modified(void* a1, bool a2, std::uint32_t a3, bool a4, bool a5)
            {
                const bool skipActiveBefore =
                    (Engine::ReadGlobalSkipLoadingScreen() != 0u && Engine::ReadGlobalLoadingScreenActive() == 0u);
                Original(a1, a2, a3, a4, a5);

                if (skipActiveBefore && Engine::ReadGlobalLoadingScreenActive() == 0u) {
                    if (Engine::ReadGlobalLoadingMenuSpinnerOnly() != 0u) {
                        Engine::WriteGlobalLoadingMenuSpinnerOnly(0u);
                    }
                    if (DockedCrossing::IsPending()) {
                        return;  // that move is yet to come
                    }
                    if (Engine::ReadGlobalAllowDeferredHavokAdd() == 0u) {
                        Engine::WriteGlobalAllowDeferredHavokAdd(1u);
                    }
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MainUpdate), Engine::Offsets::kMainUpdateStartLoadingCall, Modified };
        };

        // The game does this in two places. One type per call site, so each keeps the call it replaced.
        template <std::uint64_t Caller, std::ptrdiff_t Offset>
        struct PositionPlayer
        {
            static bool Modified(RE::PlayerCharacter* player)
            {
                return GetSingleton().HandlePositionPlayer(player, Original);
            }

            static inline REL::THook Original{ REL::ID(Caller), Offset, Modified };
        };

        struct PosPlayerForceLoadExt
        {
            static void Modified(Engine::ForceLoadingScreenCtx* ctx)
            {
                auto& ctrl = GetSingleton();
                if (ctrl.m_shipExteriorExitInFlight.load(std::memory_order_acquire) &&
                    ctx != nullptr &&
                    ctx->localReq != nullptr &&
                    ctx->localReq->skipLoadingScreen != 0u &&
                    ctx->localReq->interiorCell == nullptr) {
                    Engine::WriteGlobalSkipLoadingScreen(1u);
                    ctrl.m_raisedSkipInForceLoad = true;
                    ctrl.m_forceLoadBypassed = true;
                    return;
                }
                Original(ctx);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::PositionPlayer), Engine::Offsets::kPosPlayerForceLoadExtCall, Modified };
        };

        struct MovePlayerToInteriorCell
        {
            static void Modified(
                RE::PlayerCharacter* player, RE::NiPoint3* pos, RE::NiPoint3* rot, RE::TESObjectCELL* cell,
                bool a5, bool a6, bool a7, bool a8, std::uint32_t a9)
            {
                auto&        ctrl = GetSingleton();
                const double t0 = Engine::NowMs();
                ArrivalWaits::ArriveInside(cell);
#ifdef OSF_SHIP_PROFILE
                Bench::StartParts();
#endif
                Original(player, pos, rot, cell, a5, a6, a7, a8, a9);
#ifdef OSF_SHIP_PROFILE
                Bench::EndPart(Bench::Kind::kMoveToEnd);
#endif
                ctrl.m_moveIntMsInPos += (Engine::NowMs() - t0);

                if (!ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) || !cell) {
                    return;
                }

                BayCrossing crossing{};
                {
                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    if (ctrl.m_activeCommit.active) {
                        crossing = ctrl.m_activeCommit.crossing;
                    }
                }

                if (crossing.isBoard && crossing.doorBFormId != 0u && crossing.destCellFormId == cell->GetFormID()) {
                    const bool openedB = ctrl.KeepDoorsOpen(crossing, true);
                    if (openedB) {
                        ctrl.SetUncutBayHullHidden(true);
                    } else {
                        ctrl.RestoreUncutBayHull("ship board arrival Door B stayed shut");
                    }
                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    ctrl.m_activeCommit.openedDoorB = openedB;
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::PositionPlayer), Engine::Offsets::kPosPlayerMoveInteriorCall, Modified };
        };

        struct MovePlayerToExteriorWorldSpace
        {
            static void Modified(
                RE::PlayerCharacter* player, RE::NiPoint3* pos, RE::NiPoint3* rot, RE::TESWorldSpace* ws,
                bool a5, bool a6, bool a7, bool a8)
            {
                auto&        ctrl = GetSingleton();
                const double t0 = Engine::NowMs();
                if (pos) {
                    ArrivalWaits::ArriveOutside(ws, *pos);
                }
                Original(player, pos, rot, ws, a5, a6, a7, a8);
                ctrl.m_moveExtMsInPos += (Engine::NowMs() - t0);

                if (!ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) || !ws) {
                    return;
                }

                BayCrossing crossing{};
                {
                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    if (ctrl.m_activeCommit.active) {
                        crossing = ctrl.m_activeCommit.crossing;
                    }
                }

                if (!crossing.isBoard && crossing.doorBFormId != 0u) {
                    const bool shipReturnRetained = ShipSubSceneManager::GetSingleton().ConsumeExitReturnBayRetained();
                    const bool openedB = ctrl.KeepDoorsOpen(crossing, shipReturnRetained);
                    if (!openedB) {
                        ctrl.RestoreUncutBayHull("ship exit arrival");
                    }
                    if (shipReturnRetained && !openedB) {
                        (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("ship exit Door B open failed");
                    }

                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    ctrl.m_activeCommit.openedDoorB = openedB;
                    ctrl.m_activeCommit.shipReturnRetained = shipReturnRetained && openedB;
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::PositionPlayer), Engine::Offsets::kPosPlayerMoveExteriorCall, Modified };
        };

        struct EndLoadingScreen
        {
            static void Modified(bool a1, void* a2, bool a3, float a4, bool a5)
            {
                auto& ctrl = GetSingleton();
                if (ctrl.m_positionPlayerInFlight.load(std::memory_order_acquire)) {
                    ctrl.m_endLoadingScreenRan = true;
                }
                Original(a1, a2, a3, a4, a5);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::PositionPlayer), Engine::Offsets::kPosPlayerEndLoadingCall, Modified };
        };

        // Whenever the player is moved to another cell, the game gets ready for a loading screen: it throws away the main
        // reflections and takes new ones, and until they are ready pictures can turn white. The loading screen hides that, and
        // closing it ends these preparations. Without one the reflections change over little by little, as they do on foot.
        struct LoadScreenPlayerMoved
        {
            static RE::BSEventNotifyControl Modified(void* handler, const void* event, void* source)
            {
                if (GetSingleton().m_seamlessShipInFlight.load(std::memory_order_acquire) && Engine::ReadGlobalLoadingScreenActive() == 0u) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                return Original(handler, event, source);
            }

            static inline REL::THookVFT Original{ RE::VTABLE::LoadScreenRenderingEventHandler[3], Engine::Offsets::kLoadScreenPlayerMovedVtableSlot, Modified };
        };

        // The game has the player look where the rotation of the move says, which is straight ahead for someone who walks or
        // climbs through. It puts the first-person body there later in the move, and the first picture after it shows that
        // body's view, so the look has to be right from here on.
        struct MoveIntSetAimPitch
        {
            static void Modified(RE::Actor* actor, float pitch)
            {
                auto& ctrl = GetSingleton();
                if (ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire)) {
                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    if (ctrl.m_activeCommit.active) {
                        pitch = ctrl.m_activeCommit.crossing.aimPitch;
                    }
                }
                Original(actor, pitch);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntSetAimPitchCall, Modified };
        };

        struct MoveIntSwitchCell
        {
            static void Modified(void* tes, RE::TESObjectCELL* cell, RE::NiPoint3* pos, bool flag)
            {
#ifdef OSF_SHIP_PROFILE
                Bench::EndPart(Bench::Kind::kMoveToSwitch);
                const Bench::Scope switchTime{ Bench::Kind::kSwitchInterior };
#endif
                auto& ctrl = GetSingleton();
                DockedCrossing::OnSwitchCell(flag);

                // Temporarily raise g_bLoadingScreenActive=1 across SwitchInteriorCell
                // for seamless SpaceshipInterior boarding so native synchronous PackIn hydration completes before
                // PositionPlayer seats the player in the pilot chair ([R] Cockpit) or renders hab interiors.
                const bool syncShipPackIn =
                    ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) &&
                    cell != nullptr &&
                    Engine::ClassifyInteriorCell(cell) == InteriorCellKind::kSpaceshipInterior &&
                    Engine::ReadGlobalLoadingScreenActive() == 0u;

                if (syncShipPackIn) {
                    ctrl.m_syncShipPackInActive.store(true, std::memory_order_release);
                    Engine::WriteGlobalLoadingScreenActive(1u);
                }
                Original(tes, cell, pos, flag);
                if (syncShipPackIn) {
                    Engine::WriteGlobalLoadingScreenActive(0u);
                    ctrl.m_syncShipPackInActive.store(false, std::memory_order_release);
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntSwitchCellCall, Modified };
        };

        template <std::ptrdiff_t Offset>
        struct MoveIntFloorSnap
        {
            static void Modified(RE::Actor* actor, RE::NiPoint3* pos, bool flag)
            {
                auto& ctrl = GetSingleton();
                if (ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) &&
                    pos != nullptr && actor == RE::PlayerCharacter::GetSingleton()) {
                    bool                activeWt = false;
                    float               targetZ = 0.0f;
                    std::optional<Vec3> inShaft{};
                    {
                        std::scoped_lock lock{ ctrl.m_stateMutex };
                        const auto&      crossing = ctrl.m_activeCommit.crossing;
                        activeWt = ctrl.m_activeCommit.active;
                        targetZ = crossing.target.z;
                        if (activeWt && crossing.hatchLanding) {
                            inShaft = crossing.target;
                        }
                    }
                    if (inShaft) {
                        // There is no floor to put them on in the middle of an open hatch.
                        *pos = ToNiPoint3(*inShaft);
                    } else if (activeWt && pos->z > targetZ && pos->z - targetZ <= 0.55f) {
                        // The game aims a little higher, for the player to fall onto the floor. They are walking on it.
                        pos->z = targetZ;
                    }
                }
                Original(actor, pos, flag);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Offset, Modified };
        };

        // After a move the game lets the player fall until they stand on something. When they have not landed, it puts them
        // where they were meant to go. In a bay the fall ends 0.14 m too high, and the next pictures show the body there even
        // though the player is back in place: the body hops and the camera tips. So someone who walks through does not fall.
        // Someone who climbs through has to, or they let go of the ladder, but they never count as landed.
        // Someone who is falling already would land on the bay floor below and then start to fall again from a standstill. They
        // stay in the air instead. The game takes the damage of the real landing from the height they fell from, and the two
        // cells can be over 100 m apart, so that height has to come along.
        struct FallToGround
        {
            static bool Modified(RE::Actor* actor)
            {
                using enum Passage::Kind;
                switch (g_passage.kind) {
                case kFall:
                    Engine::SetFallStartZ(*actor, g_passage.fallStartZ);
                    return false;
                case kWalk:
                    return false;
                case kClimb:
                    (void)Original(actor);
                    return false;
                case kNone:
                    break;
                }
                return Original(actor);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntFallToGroundCall, Modified };
        };

        struct MoveIntUpdateCamera
        {
            static void Modified(RE::PlayerCharacter* player)
            {
#ifdef OSF_SHIP_PROFILE
                Bench::EndPart(Bench::Kind::kMoveToCamera);
#endif
                auto& ctrl = GetSingleton();
                if (ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire)) {
                    ActiveCommitContext snapCopy{};
                    {
                        std::scoped_lock lock{ ctrl.m_stateMutex };
                        snapCopy = ctrl.m_activeCommit;
                    }
                    const bool useContinuous = snapCopy.active && snapCopy.crossing.camSnap.valid;
                    if (Engine::SyncThirdPersonCameraForSeamlessArrival(
                            player,
                            useContinuous ? &snapCopy.crossing.camSnap : nullptr,
                            useContinuous ? snapCopy.crossing.frame.deltaYawRad : 0.0f) &&
                        useContinuous) {
                        std::scoped_lock lock{ ctrl.m_stateMutex };
                        ctrl.m_activeCommit.camSynced = true;
                    }
                }
                Original(player);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntUpdateCameraCall, Modified };
        };

        struct MoveIntResetCamRigidBody
        {
            static void Modified(std::uintptr_t cam)
            {
                auto& ctrl = GetSingleton();
                if (ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire)) {
                    ActiveCommitContext snapCopy{};
                    {
                        std::scoped_lock lock{ ctrl.m_stateMutex };
                        snapCopy = ctrl.m_activeCommit;
                    }
                    if (snapCopy.active && snapCopy.camSynced &&
                        Engine::RestoreThirdPersonCameraAfterMoveInt(snapCopy.crossing.camSnap, snapCopy.crossing.frame.deltaYawRad)) {
                        return;
                    }
                }
                Original(cam);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntResetCamRigidBodyCall, Modified };
        };

        struct SaveInternal
        {
            static bool Modified(void* mgr, void* saveFile, std::uint32_t a3, std::uint32_t a4)
            {
                auto& ctrl = GetSingleton();
                ctrl.StepOutOfOpenBay();
                ctrl.ShutOpenBaysAtOnce("SaveGuard");
                CompanionArrival::BringInNow();
                VisualSnap::GetSingleton().RestoreNow("SaveGuard");
                ShipSubSceneManager::GetSingleton().OnPreSave(Engine::NowMs(), "SaveGuard");
                const bool isSaved = Original(mgr, saveFile, a3, a4);
                DockedAirlock::OnSaved();
                return isSaved;
            }

            static inline REL::THook Original{ RE::ID::BGSSaveLoadManager::SaveGame, Engine::Offsets::kSaveMgrSaveInternalCall, Modified };
        };

        struct EvictDestroyCell
        {
            static void Modified(void* tes, RE::TESObjectCELL* cell, void* a3)
            {
                if (cell) {
                    const std::uint32_t cellId = cell->GetFormID();
                    LadderHatch::OnCellEvict(cellId);
                    ShipSubSceneManager::GetSingleton().OnCellEvict(cellId, "LoadedCellDB_Evict");
                }
                Original(tes, cell, a3);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::LoadedCellDB_Evict), Engine::Offsets::kLoadedCellDBEvictDestroyCall, Modified };
        };

        struct CacheEvictUnload3D
        {
            static void Modified(RE::TESObjectCELL* cell)
            {
                if (cell) {
                    const std::uint32_t cellId = cell->GetFormID();
                    LadderHatch::OnCellEvict(cellId);
                    ShipSubSceneManager::GetSingleton().OnCellEvict(cellId, "CacheEvictUnload3D");
                }
                Original(cell);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::CacheEvictUnloadCell), Engine::Offsets::kCacheEvictUnload3DCall, Modified };
        };

        template <std::uint64_t Caller, std::ptrdiff_t Offset>
        struct RefMoveTo
        {
            static void Modified(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ)
            {
                if (self != nullptr && self == RE::PlayerCharacter::GetSingleton() && target != nullptr) {
                    auto* const playerCell = self->parentCell;
                    auto* const targetCell = target->parentCell;
                    const bool  crossCell = (!playerCell || !targetCell || targetCell != playerCell);
                    if (crossCell) {
                        auto& shipMgr = ShipSubSceneManager::GetSingleton();
                        // A crossing that the game has not carried out yet gives way to this move.
                        GetSingleton().AbandonCrossing("external MoveTo");
                        shipMgr.DisarmTransition();
                        GetSingleton().ShutOpenBaysAtOnce("external MoveTo");
                        CompanionArrival::Forget();
                        if (shipMgr.HasAnyManagedSubScene() &&
                            (!targetCell || !shipMgr.HasManagedSubSceneForCell(targetCell->GetFormID()))) {
                            (void)shipMgr.DetachManagedSubSceneIfNeeded("external MoveTo");
                        }
                    }
                }
                Original(self, target, offX, offY, offZ);
            }

            static inline REL::THook Original{ REL::ID(Caller), Offset, Modified };
        };
    };

    bool ShipTransitionController::AreHooksInstalled()
    {
        using namespace Engine::IDs;
        using namespace Engine::Offsets;
        return Engine::AreInstalled<
            Hooks::DoorActivate, Hooks::LockAfterDoorUse, Hooks::ToggleUsedDoor, Hooks::DoorHandleOpen, Hooks::AnimGraphInstantiate,
            Hooks::SwapTeleportRequest, Hooks::MainWaitPumpMessages, Hooks::MainUpdateStartLoadingScreen,
            Hooks::PositionPlayer<MainPositionPlayerCaller1, kMainCaller1PositionCall>,
            Hooks::PositionPlayer<MainPositionPlayerCaller2, kMainCaller2PositionCall>,
            Hooks::PosPlayerForceLoadExt, Hooks::MovePlayerToInteriorCell, Hooks::MovePlayerToExteriorWorldSpace,
            Hooks::EndLoadingScreen, Hooks::LoadScreenPlayerMoved,
            Hooks::MoveIntSetAimPitch, Hooks::MoveIntSwitchCell,
            Hooks::MoveIntFloorSnap<kMoveIntFloorSnapSetPosCall>, Hooks::MoveIntFloorSnap<kMoveIntFloorSnapSetPosCall2>,
            Hooks::FallToGround, Hooks::MoveIntUpdateCamera, Hooks::MoveIntResetCamRigidBody,
            Hooks::SaveInternal, Hooks::EvictDestroyCell, Hooks::CacheEvictUnload3D,
            Hooks::RefMoveTo<RefMoveToCaller1, kRefMoveToCall1>, Hooks::RefMoveTo<RefMoveToCaller2, kRefMoveToCall2>,
            Hooks::RefMoveTo<RefMoveToCallerConsole, kRefMoveToCallConsole>,
            Hooks::RefMoveTo<RefMoveToCallerTask1, kRefMoveToCallTask1>, Hooks::RefMoveTo<RefMoveToCallerTask2, kRefMoveToCallTask2>>();
    }

    bool ShipTransitionController::IsWalkInBayOpen() const
    {
        std::scoped_lock lock{ m_stateMutex };
        return Hooks::GetOpenBayDoorsLocked(*this).nearDoor != 0u;
    }

    BayDoorPress ShipTransitionController::GetBayDoorPress(std::uint32_t doorId, Vec3 playerPos) const
    {
        std::scoped_lock lock{ m_stateMutex };
        return Hooks::GetOpenBayDoorsLocked(*this).PlayerPress(doorId, GetOpenBayFrameLocked(), playerPos);
    }

    bool ShipTransitionController::HoldOpeningDoor(RE::TESObjectREFR& door, RE::PlayerCharacter& player)
    {
        if (Hooks::GetOpenBayDoors().Contains(door.GetFormID())) {
            return true;
        }
        auto* const self = Engine::GetDoorOpenCloseForm(&door);
        if (!self || Engine::GetDoorOpenState(&door) != DoorOpenState::kOpening) {
            return false;
        }
        GoThroughDoor(self, &door, &player, DoorUse::kActivate);
        return true;
    }

    void ShipTransitionController::GoThroughDoor(
        void* self, RE::TESObjectREFR* doorRef, RE::PlayerCharacter* player, DoorUse use)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope openTime{ Bench::Kind::kOpen };
#endif
        Engine::DoorInfo info{};
        if (!Engine::InspectDoor(doorRef, info) || !info.teleportData) {
            if (use != DoorUse::kActivate) {
                Hooks::DoorHandleOpen::Original(self, doorRef, player);
            }
            return;
        }

        const double nowMs = Engine::NowMs();
        if (!PrepareDoorTransition(use,
                [&] { return TryEnterBayWalkThroughHold(doorRef, info, player, nowMs); },
                [&] { ShutHeldDoor(doorRef, true, false); })) {
            return;
        }

        const auto eval = ShipSubSceneManager::GetSingleton().EvaluateDoorTransition(info, player);
        if (!eval.isShipCandidate || !eval.eligible) {
            if (eval.isShipCandidate) {
                REX::INFO("[Ship] Door REJECT dir={} door=0x{:08X} reason={}",
                    ToString(eval.direction), info.doorFormId, ToString(eval.rejectReason));
            }
            Hooks::DoorHandleOpen::Original(self, doorRef, player);
            return;
        }

        ShipSubSceneManager::GetSingleton().ArmTransition(eval.direction, nowMs);

        REX::DEBUG("[Ship] Door SEAMLESS dir={} door=0x{:08X} walkThroughCommit={}",
            ToString(eval.direction), doorRef->GetFormID(), use == DoorUse::kCrossing);

        auto&      teleport = *info.teleportData;
        const auto flagsBefore = teleport.flags;
        teleport.flags.set(RE::DoorTeleportData::Flag::kNoLoadScreen);
        m_inScopedNoFadeActivation = true;
        Hooks::DoorHandleOpen::Original(self, doorRef, player);
        teleport.flags = flagsBefore;
        m_inScopedNoFadeActivation = false;
    }

    void ShipTransitionController::FinishBayCrossing(RE::PlayerCharacter& player, const BayCrossing& crossing, bool isDoorBOpen)
    {
        const auto  arrived = player.GetPosition();
        const float pushedMeters = std::hypot(arrived.x - crossing.target.x, arrived.y - crossing.target.y);
        const auto  target = ToNiPoint3(isDoorBOpen ? crossing.target : MoveClearOfShutDoor(crossing.frame, crossing.target));
        // The game's floor check can still leave the player a little above the target, and in front of a door that stayed shut
        // the target is another one.
        (void)Engine::SetActorPosition(&player, target);
        if (isDoorBOpen) {
            KeepWalkingSpeed(crossing.velocity);
        } else {
            Engine::PlayDoorCloseSound(RE::TESForm::LookupByID<RE::TESObjectREFR>(crossing.doorBFormId));
        }
        REX::DEBUG("[Ship] Bay CROSSED dir={} atSeam={} target=({:.2f},{:.2f},{:.2f}) heading={:.2f} pushedMeters={:.2f} offTargetMeters={:.2f} walkingMps={:.2f}",
            crossing.isBoard ? "BoardDoor" : "ExitDoor", crossing.frame.atSeam, target.x, target.y, target.z,
            player.GetAngle().z, pushedMeters, player.GetPosition().GetDistance(target),
            std::hypot(crossing.velocity.x, crossing.velocity.y));
    }

    void ShipTransitionController::FinishHatchCrossing(RE::PlayerCharacter& player, const BayCrossing& crossing)
    {
        auto&      ships = ShipSubSceneManager::GetSingleton();
        const bool isInsideKept = !crossing.isBoard && ships.ConsumeExitReturnBayRetained();
        (void)Engine::SetActorPosition(&player, ToNiPoint3(crossing.target));
        if (LadderHatch::OnCrossed(player, crossing.velocity.z, isInsideKept)) {
            (void)Engine::SetActorVelocity(player, crossing.velocity);  // being moved stops the player
            return;
        }
        // It had to shut, as for a save, so there is no shaft to carry on in.
        (void)Engine::SetActorPosition(&player, ToNiPoint3(*crossing.hatchLanding));
        if (isInsideKept) {
            (void)ships.DetachManagedSubSceneIfNeeded("the hatch has shut");
        }
    }

    bool ShipTransitionController::HandlePositionPlayer(
        RE::PlayerCharacter*                          player,
        const REL::THook<bool(RE::PlayerCharacter*)>& original)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope hookTime{ Bench::Kind::kPositionHook };
#endif
        const double startMs = Engine::NowMs();

        const auto direction = ShipSubSceneManager::GetSingleton().TakeArmedTransition();
        const bool isSeamlessShip = direction != ShipTransitionDirection::kNone;
        const bool isLandedExit = IsLandedExitDirection(direction);
        const bool hadAutosaveBefore = Engine::IsSaveLoadManagerAutosavePending();

        DockedCrossing::Move airlockMove{ player };

        // Clean up any stale open walk-through / arrival door before entering the new cell
        std::uint32_t staleFarDoorOfA = 0u;
        std::uint32_t staleFarDoorOfB = 0u;
        bool          staleDetachShip = false;
        bool          staleBay = false;
        bool          walksThroughBay = false;
        std::uint32_t staleDoorACloseId = 0u;
        std::uint32_t staleDoorBCloseId = 0u;

        std::optional<CompanionEntrance> hatchEntrance;
        Passage                          passage{};
        {
            std::scoped_lock lock{ m_stateMutex };
            m_waitingDoor.reset();
            if (m_walkThrough.active) {
                staleDoorACloseId = m_walkThrough.doorFormId;
                staleFarDoorOfA = m_walkThrough.linkedDoorFormId;
                staleDetachShip = m_walkThrough.isBoard && !isSeamlessShip;
                staleBay = true;
                m_walkThrough = WalkThroughSession{};
            }
            if (m_arrivalDoor.active) {
                staleDoorBCloseId = m_arrivalDoor.doorFormId;
                staleFarDoorOfB = m_arrivalDoor.partnerDoorFormId;
                staleDetachShip = staleDetachShip || (m_arrivalDoor.detachShipSubSceneOnClose && !isSeamlessShip);
                staleBay = true;
                m_arrivalDoor = ArrivalDoorWatch{};
            }

            m_activeCommit = ActiveCommitContext{};
            if (m_pendingCrossing &&
                direction == (m_pendingCrossing->isBoard ? ShipTransitionDirection::kBoardDoor : ShipTransitionDirection::kExitDoor)) {
                walksThroughBay = true;
                m_activeCommit.active = true;
                m_activeCommit.crossing = *m_pendingCrossing;
                passage.kind = Passage::Kind::kWalk;
                if (m_pendingCrossing->hatchLanding) {
                    hatchEntrance = CompanionEntrance{ m_pendingCrossing->frame.doorBPos, *m_pendingCrossing->hatchLanding };
                    passage.kind = Passage::Kind::kClimb;
                }
                if (m_pendingCrossing->fallStartZ) {
                    passage = { Passage::Kind::kFall, *m_pendingCrossing->fallStartZ };
                }
            } else if (m_pendingCrossing && !m_pendingCrossing->hatchLanding) {
                staleDoorACloseId = m_pendingCrossing->doorAFormId;
                staleFarDoorOfA = m_pendingCrossing->doorBFormId;
                staleBay = true;
            }
            m_pendingCrossing.reset();
        }

        ShutFarDoor(staleFarDoorOfA, true, "PositionPlayer begin cleanup");
        ShutFarDoor(staleFarDoorOfB, true, "PositionPlayer begin cleanup");
        if (staleBay) {
            RestoreUncutBayHull("PositionPlayer begin cleanup");
        }
        if (staleDoorACloseId != 0u) {
            ShutHeldDoor(RE::TESForm::LookupByID<RE::TESObjectREFR>(staleDoorACloseId), true, false);
        }
        if (staleDoorBCloseId != 0u) {
            SnapCloseDoorRef(RE::TESForm::LookupByID<RE::TESObjectREFR>(staleDoorBCloseId), true, false);
        }
        if (staleDetachShip) {
            (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("PositionPlayer begin cleanup");
        }

        constexpr auto kOtherWay = "the player leaves another way";
        if (!hatchEntrance) {
            LadderHatch::SnapShut(kOtherWay);
        }
        if (!walksThroughBay) {
            BayAirlock::Abort(kOtherWay);
        }

        // Fast travel, a quest teleport and the like leave no use for a ship interior that is loaded ahead.
        if (!isSeamlessShip && !airlockMove) {
            (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("non-ship PositionPlayer");
        }
        // The game would put the player right into the room at a docking door.
        if (!airlockMove) {
            DockedAirlock::PutAwaySoon(kOtherWay);
        }

        m_forceLoadBypassed = false;
        m_raisedSkipInForceLoad = false;
        m_endLoadingScreenRan = false;
        m_loadMenuOpenedInPos = false;
        m_faderMenuOpenedInPos = false;
        m_moveIntMsInPos = 0.0;
        m_moveExtMsInPos = 0.0;

        m_positionPlayerInFlight.store(true, std::memory_order_release);
        m_seamlessShipInFlight.store(isSeamlessShip, std::memory_order_release);
        m_shipExteriorExitInFlight.store(isSeamlessShip && isLandedExit, std::memory_order_release);

        bool result = false;
        {
            ScopedPostLoadBudget          postLoadGuard{ isSeamlessShip };
            const ArrivalWaits::Scope     arrivalWaits{ isSeamlessShip };
            const CompanionArrival::Scope companions{ walksThroughBay, hatchEntrance };
            g_passage = passage;
#ifdef OSF_SHIP_PROFILE
            const Bench::Scope engineTime{ Bench::Kind::kPositionEngine };
#endif
            result = original(player);
            g_passage = {};
        }

        m_shipExteriorExitInFlight.store(false, std::memory_order_release);
        m_seamlessShipInFlight.store(false, std::memory_order_release);
        m_positionPlayerInFlight.store(false, std::memory_order_release);
        airlockMove.Finish(result);

        const double endMs = Engine::NowMs();
        const double totalMs = endMs - startMs;

        // The game has not moved the player. While a message box is open it refuses and asks again every frame, so all of this
        // has to be ready for the next time. If it does not ask again, both run out.
        if (isSeamlessShip && !result) {
            {
                std::scoped_lock lock{ m_stateMutex };
                if (m_activeCommit.active) {
                    m_pendingCrossing = m_activeCommit.crossing;
                    m_pendingCrossing->requestedMs = endMs;
                }
                m_activeCommit = ActiveCommitContext{};
            }
            ShipSubSceneManager::GetSingleton().ArmTransition(direction, endMs);
            return false;
        }

        // Hold the bSaveOnTravel autosave back while a bay is open or the player is still in the docked airlock.
        if (isSeamlessShip || airlockMove) {
            bool wasFlushingAutosave = false;
            {
                std::scoped_lock lock{ m_stateMutex };
                wasFlushingAutosave = m_deferredAutosave.flushingNow;
            }
            if ((!hadAutosaveBefore || wasFlushingAutosave) && Engine::IsSaveLoadManagerAutosavePending()) {
                if (Engine::ClearSaveLoadManagerPendingAutosave()) {
                    std::scoped_lock lock{ m_stateMutex };
                    m_deferredAutosave.Arm(endMs);
                }
            }
        }

        // Post-transition flag hygiene
        if (m_raisedSkipInForceLoad && Engine::ReadGlobalSkipLoadingScreen() != 0u) {
            Engine::WriteGlobalSkipLoadingScreen(0u);
        }
        if (isSeamlessShip) {
            if (Engine::ReadGlobalLoadingScreenActive() == 0u) {
                if (Engine::ReadGlobalSkipLoadingScreen() != 0u) {
                    Engine::WriteGlobalSkipLoadingScreen(0u);
                }
                if (Engine::ReadGlobalLoadingMenuSpinnerOnly() != 0u) {
                    Engine::WriteGlobalLoadingMenuSpinnerOnly(0u);
                }
                if (Engine::ReadGlobalAllowDeferredHavokAdd() == 0u) {
                    Engine::WriteGlobalAllowDeferredHavokAdd(1u);
                }
            }

            if (!m_endLoadingScreenRan && (m_forceLoadBypassed || !isLandedExit)) {
#ifdef OSF_SHIP_PROFILE
                const Bench::Scope finalizeTime{ Bench::Kind::kFinalize };
#endif
                bool wentThrough = false;
                {
                    std::scoped_lock lock{ m_stateMutex };
                    wentThrough = m_activeCommit.openedDoorB || m_activeCommit.crossing.hatchLanding;
                }
                if (m_forceLoadBypassed) {
                    Engine::RunMinimalExteriorFinalizer();
                } else {
                    Engine::SnapFadeNodes();
                }
                // Someone who walks or climbs through sees the same things before and after, so the lighting has to carry on.
                if (wentThrough) {
                    LightingBlend::Start();
                } else {
                    Engine::RestartExposure();
                }
                VisualSnap::GetSingleton().ArmOnArrival(m_forceLoadBypassed ? "landed ship exit" : "ship interior arrival", !wentThrough);
            }

            (void)Engine::ClearPlayerPendingTravelAutosaveBit(player);

            const std::uint32_t depDoorId = m_swappedDoorFormId;
            if (auto* const depDoor = depDoorId != 0u ? RE::TESForm::LookupByID<RE::TESObjectREFR>(depDoorId) : nullptr) {
                const auto depBase = depDoor->GetBaseObject();
                if (IsLandedDoorDirection(direction) && !walksThroughBay &&
                    depBase && IsOpenableHorizontalShipDoor(depBase->GetFormID())) {
                    // A bay that took the player through at once is not held open. It would still stand open afterwards, with
                    // nothing behind it to walk into.
                    SnapCloseDoorRef(depDoor, true, false);
                } else {
                    // Clear orphaned DoorAnimInProgress on departing door
                    (void)Engine::ClearDoorAnimInProgress(depDoor);
                }
            }

            ActiveCommitContext doneCommit{};
            {
                std::scoped_lock lock{ m_stateMutex };
                doneCommit = std::exchange(m_activeCommit, {});
            }
            const auto& crossing = doneCommit.crossing;
            if (doneCommit.active && player) {
                if (crossing.hatchLanding) {
                    FinishHatchCrossing(*player, crossing);
                } else {
                    FinishBayCrossing(*player, crossing, doneCommit.openedDoorB);
                }
            }

            // Arm arrival Door B watch for horizontal landing bay walk-throughs
            if (doneCommit.active && doneCommit.openedDoorB && crossing.doorBFormId != 0u &&
                player && player->parentCell) {
                std::scoped_lock lock{ m_stateMutex };
                m_arrivalDoor = ArrivalDoorWatch{};
                m_arrivalDoor.active = true;
                m_arrivalDoor.isExterior = !crossing.isBoard;
                m_arrivalDoor.detachShipSubSceneOnClose = !crossing.isBoard && doneCommit.shipReturnRetained;
                m_arrivalDoor.returnWalkArmed = false;
                m_arrivalDoor.doorFormId = crossing.doorBFormId;
                m_arrivalDoor.partnerDoorFormId = crossing.doorAFormId;
                m_arrivalDoor.cellFormId = player->parentCell->GetFormID();
                m_arrivalDoor.worldSpaceFormId = GetOutdoorWorldId(*player->parentCell);
                m_arrivalDoor.partnerWorldSpaceFormId = crossing.sourceWorldSpaceFormId;
                m_arrivalDoor.shipHandle = crossing.shipHandle;
                m_arrivalDoor.shipFormId = crossing.shipFormId;
                m_arrivalDoor.doorPos = crossing.frame.doorBPos;
                m_arrivalDoor.flippedFrame = FlipDoorwayFrame(crossing.frame);
                m_arrivalDoor.lastTickMs = endMs;
                m_arrivalDoor.elapsedActiveMs = 0.0;
            }
        } else {
            std::scoped_lock lock{ m_stateMutex };
            m_activeCommit = ActiveCommitContext{};
        }

        // Hand off managed shipSubScene ownership to engine if player arrived inside it
        if (player && player->parentCell) {
            ShipSubSceneManager::GetSingleton().OnShipBoardCommitComplete(player->parentCell->GetFormID());
        }

        ShipSubSceneManager::GetSingleton().OnPositionPlayerCompleted(
            endMs, isSeamlessShip, isLandedExit, totalMs,
            m_moveIntMsInPos, m_moveExtMsInPos, m_loadMenuOpenedInPos, m_faderMenuOpenedInPos);

        m_swappedDoorFormId = 0u;
        m_swappedSkipLoading = false;
        return result;
    }
}
