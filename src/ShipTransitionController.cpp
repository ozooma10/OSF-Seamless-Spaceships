#include "ShipTransitionController.h"

#include "ArrivalWaits.h"
#include "CompanionArrival.h"
#include "Config.h"
#include "Crosshair.h"
#include "DockedHatch.h"
#include "LadderClimb.h"
#include "LadderHatch.h"
#include "LandingRamp.h"
#include "LightingBlend.h"
#include "OSF/LocomotionAPI.h"
#include "ShipSubSceneManager.h"
#include "VisualSnap.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <utility>
#include <vector>

namespace OSF::Seamless
{
    namespace
    {
        constexpr double        kShipLoadTimeoutMs = 15000.0;  // seen: over 4 s on a PC that is busy with something else

        // How the player themself makes the move that is under way.
        enum class Passage
        {
            kNone,  // the game takes them there
            kWalk,
            kClimb,
        };
        Passage g_passage{ Passage::kNone };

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
                if (Engine::SetPlayerPositionSafe(player, onFloor)) {
                    // Being moved also stops the player.
                    (void)Engine::SetActorVelocity(*player, velocity);
                    REX::DEBUG("[Ship] Bay floor: lifted the player {:.2f} m", onFloor.z - pos.z);
                    pos = onFloor;
                }
            }
            return pos;
        }

        // Closing a door on the player shoves them through it and under the floor. Call this before closing one at once.
        void MoveOutOfDoorway(RE::PlayerCharacter& player, const DoorwayFrame& frame)
        {
            const auto pos = player.GetPosition();
            if (const auto clear = StepOutOfDoorway(frame, Vec3{ pos.x, pos.y, pos.z })) {
                (void)Engine::SetPlayerPositionSafe(&player, RE::NiPoint3{ clear->x, clear->y, clear->z });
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

        // The doors of a bay that is held open. They open at once, but the next picture would still show them shut, right in
        // front of the player. The game also says that a door is open after a change of cells has shut it, so this goes by
        // where the leaf is. None of them is solid until the player is clear of it.
        class OpenedDoors
        {
        public:
            bool Open(RE::TESObjectREFR& door)
            {
                const auto hiddenParts = OpenHidden(door);
                if (!hiddenParts) {
                    return false;
                }
                std::scoped_lock lock{ m_mutex };
                auto&            entry = GetEntryLocked(door.GetFormID());
                entry.hiddenParts |= *hiddenParts;
                entry.watch = OpenedDoorWatch{};
                return true;
            }

            // Only before the player crosses, while the leaf is known to stand open, to tell afterwards whether it still does.
            void RememberOpenPose(RE::TESObjectREFR& door)
            {
                const float      pose = Engine::MeasureDoorPose(door);
                std::scoped_lock lock{ m_mutex };
                GetEntryLocked(door.GetFormID()).openPose = pose;
            }

            // For a door that is about to shut.
            void Remove(std::uint32_t formId)
            {
                std::uint64_t hiddenParts = 0;
                {
                    std::scoped_lock lock{ m_mutex };
                    const auto       entry = std::ranges::find(m_doors, formId, &Entry::formId);
                    if (entry == m_doors.end()) {
                        return;
                    }
                    hiddenParts = entry->hiddenParts;
                    m_doors.erase(entry);
                }
                (void)Engine::SetRefPartsHidden(RE::TESForm::LookupByID<RE::TESObjectREFR>(formId), false, hiddenParts);
            }

            // For a world that is being torn down, where nothing may be touched any more.
            void Forget()
            {
                std::scoped_lock lock{ m_mutex };
                m_doors.clear();
            }

            void OnFrame()
            {
                const auto* const main = RE::Main::GetSingleton();
                if (!main || main->quitGame || main->resetGame) {
                    Forget();
                    return;
                }
                std::vector<Entry> watched;
                {
                    std::scoped_lock lock{ m_mutex };
                    std::ranges::copy_if(m_doors, std::back_inserter(watched), [](const Entry& entry) { return entry.watch.has_value(); });
                }
                for (auto& entry : watched) {
                    Watch(entry);
                }
                std::scoped_lock lock{ m_mutex };
                for (const auto& entry : watched) {
                    if (const auto kept = std::ranges::find(m_doors, entry.formId, &Entry::formId); kept != m_doors.end()) {
                        *kept = entry;
                    }
                }
            }

        private:
            struct Entry
            {
                std::uint32_t                  formId{ 0 };
                float                          openPose{ 0.0f };  // 0 while it is not known
                std::uint64_t                  hiddenParts{ 0 };
                std::optional<OpenedDoorWatch> watch{};
            };

            [[nodiscard]] Entry& GetEntryLocked(std::uint32_t formId)
            {
                const auto entry = std::ranges::find(m_doors, formId, &Entry::formId);
                return entry != m_doors.end() ? *entry : m_doors.emplace_back(Entry{ .formId = formId });
            }

            // Returns what it had to hide, or nothing when the door does not open.
            [[nodiscard]] static std::optional<std::uint64_t> OpenHidden(RE::TESObjectREFR& door)
            {
                (void)Engine::ClearDoorAnimInProgress(&door);
                if (Engine::GetDoorOpenState(&door) == DoorOpenState::kOpen) {
                    (void)Engine::SetDoorOpenAnim(&door, false, true);  // or its animation may take it for open and do nothing
                }
                if (!Engine::SetDoorOpenAnim(&door, true, true)) {
                    return std::nullopt;
                }
                (void)g_passableRefs.Add(&door);
                return Engine::SetRefPartsHidden(&door, true);
            }

            static void Watch(Entry& entry)
            {
                constexpr float kToleranceMeters = 0.5f;  // of what all of its pieces move, together 89 m for a Taiyo hatch

                auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(entry.formId);
                if (!door || door->IsDisabled() || door->IsDeleted() || !door->Get3D(false)) {
                    entry.hiddenParts = 0;
                    entry.watch.reset();
                    return;
                }
                const float pose = Engine::MeasureDoorPose(*door);
                const bool  looksOpen = entry.openPose == 0.0f || std::fabs(pose - entry.openPose) < kToleranceMeters;
                using enum OpenedDoorWatch::Step;
                switch (entry.watch->Advance(looksOpen)) {
                case kWait:
                    break;
                case kShow:
                    (void)Engine::SetRefPartsHidden(door, false, std::exchange(entry.hiddenParts, 0));
                    break;
                case kOpenAgain:
                    REX::INFO("[Ship] Bay door 0x{:08X} was shut again, so it opens once more (pose {:.2f}, open {:.2f})",
                        entry.formId, pose, entry.openPose);
                    entry.hiddenParts |= OpenHidden(*door).value_or(0);
                    break;
                case kDone:
                    if (!looksOpen) {
                        REX::WARN("[Ship] Bay door 0x{:08X} looks shut although the way through it is open", entry.formId);
                    }
                    entry.watch.reset();
                    break;
                }
            }

            std::mutex         m_mutex;
            std::vector<Entry> m_doors;
        };
        OpenedDoors g_openedDoors;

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

        void SnapCloseDoorRef(RE::TESObjectREFR* doorRef, bool instant, bool playSfx)
        {
            if (!doorRef || doorRef->IsDisabled() || doorRef->IsDeleted()) {
                return;
            }
            g_openedDoors.Remove(doorRef->GetFormID());
            g_passableRefs.Remove(doorRef->GetFormID());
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

        // At once, because the player only sees it through the near door, which shuts in front of it.
        void ShutFarDoor(std::uint32_t formId, const char* reason)
        {
            RestoreHiddenRefById(formId, reason);
            SnapCloseDoorRef(RE::TESForm::LookupByID<RE::TESObjectREFR>(formId), true, false);
        }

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
            !LadderClimb::AreHooksInstalled() || !LadderHatch::AreHooksInstalled() || !LandingRamp::AreHooksInstalled() ||
            !Crosshair::AreHooksInstalled()) {
            REL::FHookStore::GetSingleton()->Disable();
            REX::ERROR("[Hook] Not every hook could be installed, so the mod does nothing");
            return false;
        }
        REX::INFO("[Hook] Installed");
        return true;
    }

    void ShipTransitionController::OnDataLoaded()
    {
        LandingRamp::OnDataLoaded();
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
                } else {
                    // Shut open bay doors before the ship's interior is detached.
                    SnapCloseAllOpenBayDoorsForSave("LoadingMenu opened");
                    (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("LoadingMenu opened");
                }
            } else if (std::strcmp(name, "FaderMenu") == 0) {
                if (m_positionPlayerInFlight.load(std::memory_order_acquire)) {
                    m_faderMenuOpenedInPos = true;
                }
            } else if (std::strcmp(name, "SpaceshipEditorMenu") == 0) {
                SnapCloseAllOpenBayDoorsForSave("SpaceshipEditorMenu opened");
                ShipSubSceneManager::GetSingleton().OnSpaceshipEditorMenuChanged();
                (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("SpaceshipEditorMenu opened");
            } else if (std::strcmp(name, "MainMenu") == 0) {
                ResetRuntimeState("MainMenu opened");
            }
        } else {
            if (std::strcmp(name, "SpaceshipEditorMenu") == 0) {
                // Both opening and closing the Ship Builder can replace the ship's doors.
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
        if (event.status == RE::SaveLoadEvent::Status::kBegin && IsSaveLoad(event.opType)) {
            constexpr auto kReason = "save load";
            StepOutOfOpenBay();
            AbandonCrossing(kReason);
            SnapCloseAllOpenBayDoorsForSave(kReason);
            (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded(kReason);
            ResetRuntimeState(kReason);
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
        return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl ShipTransitionController::ProcessEvent(
        const RE::TESLoadGameEvent&,
        RE::BSTEventSource<RE::TESLoadGameEvent>*)
    {
        ResetRuntimeState("TESLoadGameEvent");
        return RE::BSEventNotifyControl::kContinue;
    }

    void ShipTransitionController::ResetRuntimeState(const char* reason)
    {
        const double nowMs = Engine::NowMs();
        {
            std::scoped_lock lock{ m_stateMutex };
            m_walkThrough = WalkThroughSession{};
            m_pendingCrossing.reset();
            m_activeCommit = ActiveCommitContext{};
            m_arrivalDoor = ArrivalDoorWatch{};
            m_deferredAutosave = DeferredTravelAutosaveState{};
            m_suppressedStaleHandleOpenDoorId = 0u;
            m_suppressedStaleHandleOpenUntilMs = 0.0;
        }
        m_openStroudBayHullFormId.store(0u, std::memory_order_release);
        g_openedDoors.Forget();
        g_passableRefs.Forget();
        VisualSnap::GetSingleton().RestoreNow(reason ? reason : "reset");
        LightingBlend::Stop();
        CompanionArrival::Forget();
        DockedHatch::Forget();
        LadderHatch::Forget();
        ShipSubSceneManager::GetSingleton().OnWorldTeardown(nowMs, reason ? reason : "reset");
    }

    void ShipTransitionController::OpenStroudBayHullNearDoor(
        RE::TESWorldSpace* ws,
        const Vec3&        extDoorPos,
        bool               viewedFromInside,
        const char*        reason)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope hull{ Bench::Kind::kHull };
#endif
        if (!ws) {
            return;
        }
        auto* persistCell = ws->GetPersistentCell(false);
        if (!persistCell) {
            return;
        }
        const RE::NiPoint3 origin{ extDoorPos.x, extDoorPos.y, extDoorPos.z };
        std::uint32_t      bestId = 0u;
        float              bestDist = 6.5f;
        persistCell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
            if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            const auto base = ref->GetBaseObject();
            if (!base || !IsStroudBayUncutHullShellBase(base->GetFormID())) {
                return RE::BSContainer::ForEachResult::kContinue;
            }
            const float d = ref->GetPosition().GetDistance(origin);
            if (d < bestDist) {
                bestDist = d;
                bestId = ref->GetFormID();
            }
            return RE::BSContainer::ForEachResult::kContinue;
        });

        if (bestId == 0u) {
            return;
        }
        const std::uint32_t prevId = m_openStroudBayHullFormId.load(std::memory_order_acquire);
        if (prevId != 0u && prevId != bestId) {
            RestoreStroudBayHull("superseded Stroud bay hull");
        }
        auto* const hullRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(bestId);
        if (!hullRef) {
            return;
        }
        m_openStroudBayHullFormId.store(bestId, std::memory_order_release);
        const bool passable = g_passableRefs.Add(hullRef);
        SetStroudBayHullHidden(viewedFromInside);
        REX::INFO("[Ship] Opened Stroud bay hull shell 0x{:08X} passable={} hidden={} (dist={:.2f}m reason={})",
            bestId, passable, viewedFromInside, bestDist, reason ? reason : "");
    }

    void ShipTransitionController::SetStroudBayHullHidden(bool hidden)
    {
        if (auto* hullRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(
                m_openStroudBayHullFormId.load(std::memory_order_acquire))) {
            (void)Engine::SetRefVisualHidden(hullRef, hidden);
        }
    }

    void ShipTransitionController::RestoreStroudBayHull(const char* reason)
    {
        const std::uint32_t id = m_openStroudBayHullFormId.exchange(0u, std::memory_order_acq_rel);
        if (id == 0u) {
            return;
        }
        RestoreHiddenRefById(id, reason);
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

    bool ShipTransitionController::TryEnterBayWalkThroughHold(
        RE::TESObjectREFR*      doorRef,
        const Engine::DoorInfo& info,
        RE::PlayerCharacter*    player,
        double                  nowMs)
    {
        if (!doorRef || !player || !player->parentCell ||
            !IsOpenableHorizontalShipDoor(info.baseFormId) || !Engine::HasDoorAnimGraph(doorRef)) {
            return false;
        }

        const auto wtCtx = ShipSubSceneManager::GetSingleton().EvaluateWalkThroughForDoor(info, player);
        if (!wtCtx.eligible) {
            if (wtCtx.rejectReason != ShipWalkThroughRejectReason::kDisabledByConfig) {
                LogBayHoldSkip(info, ToString(wtCtx.rejectReason));
            }
            return false;
        }

        auto* const openCloseSelf = Engine::GetDoorOpenCloseForm(doorRef);
        if (!openCloseSelf) {
            LogBayHoldSkip(info, "NoOpenCloseController");
            return false;
        }

        DoorwayFrame  frame{};
        std::uint32_t linkedDoorId = 0u;
        if (!Engine::InspectPairedShipDoor(
                info, player->GetPosition(), wtCtx.resolvedWs, wtCtx.shipFormId, frame, linkedDoorId)) {
            LogBayHoldSkip(info, "DoorPairGeometry");
            return false;
        }
        if (!frame.atSeam) {
            REX::WARN("[Ship] Bay doors 0x{:08X} and 0x{:08X} do not meet on ship 0x{:08X}, so crossing will move the player",
                info.doorFormId, linkedDoorId, wtCtx.shipFormId);
        }

        const auto curState = Engine::GetDoorOpenState(doorRef);
        if (curState == DoorOpenState::kClosed || curState == DoorOpenState::kClosing) {
            if (!Engine::SetDoorOpenAnim(doorRef, true, false)) {
                LogBayHoldSkip(info, "DoorWouldNotOpen");
                return false;
            }
        }

        if (wtCtx.isBoard) {
            if (!ShipSubSceneManager::GetSingleton().PromoteOrPreMountForBayHold(
                    wtCtx.shipHandle, wtCtx.shipFormId, info.destCell)) {
                return false;
            }
        }

        FarDoor farDoor{};
        AdvanceFarDoor(linkedDoorId, farDoor, 0.0);
        OpenStroudBayHullNearDoor(
            wtCtx.isBoard ? player->parentCell->cellWorldspace : wtCtx.resolvedWs,
            wtCtx.isBoard ? frame.doorAPos : frame.doorBPos,
            !wtCtx.isBoard,
            wtCtx.isBoard ? "ship board OPEN_HOLD" : "ship exit OPEN_HOLD");

        {
            std::scoped_lock lock{ m_stateMutex };
            m_walkThrough = WalkThroughSession{};
            m_walkThrough.active = true;
            m_walkThrough.openCloseSelf = openCloseSelf;
            m_walkThrough.doorRef = doorRef;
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

        REX::INFO("[Ship] Bay OPEN_HOLD dir={} doorA=0x{:08X} doorB=0x{:08X} ship=0x{:08X} atSeam={} crossAt=({:.2f},{:.2f},{:.2f})",
            wtCtx.isBoard ? "BoardDoor" : "ExitDoor", info.doorFormId, linkedDoorId, wtCtx.shipFormId,
            frame.atSeam, frame.doorAPos.x, frame.doorAPos.y, frame.doorAPos.z);
        return true;
    }

    void ShipTransitionController::OnFrame()
    {
#ifdef OSF_SHIP_PROFILE
        { const Bench::Scope timer{ Bench::Kind::kTimer }; }
        const Bench::Scope frameTime{ Bench::Kind::kFrame };
#endif
        const double nowMs = Engine::NowMs();

        VisualSnap::GetSingleton().OnFrame();
        ServiceWalkThrough(nowMs);
        ServiceArrivalDoor(nowMs);
        GiveUpStaleCrossing(nowMs);
        LadderHatch::OnFrame(nowMs);
        const auto dockingHatch = DockedHatch::OnFrame(nowMs);
        if (auto* const hatch = dockingHatch.goThrough) {
            GoThroughDoor(Engine::GetDoorOpenCloseForm(hatch), hatch, RE::PlayerCharacter::GetSingleton(), false);
        } else if (dockingHatch.shut) {
            ShutHeldDoor(dockingHatch.shut, false, true);
        }
        g_openedDoors.OnFrame();
        ServiceDeferredTravelAutosave(nowMs);
        if (CompanionArrival::IsWaiting() && !IsInMenuOrLoading() && !LadderHatch::IsPlayerOnTheWay()) {
            CompanionArrival::OnFrame(nowMs);
        }

        bool walkThroughBusy = LadderHatch::IsOpen();
        {
            std::scoped_lock lock{ m_stateMutex };
            walkThroughBusy = walkThroughBusy || m_walkThrough.active || m_arrivalDoor.active;
        }
        ShipSubSceneManager::GetSingleton().OnFrame(nowMs, walkThroughBusy);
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
        const auto& cfg = ConfigManager::GetSingleton().Get();
        if (ShouldDeferShipDetachOnExitReturn(cfg.ship, cfg.enabled, !crossing.isBoard, crossing.shipHandle)) {
            ShipSubSceneManager::GetSingleton().ArmDeferExitDetachForReturnBay(
                crossing.shipHandle, crossing.shipFormId, player.parentCell->GetFormID());
        }
        {
            std::scoped_lock lock{ m_stateMutex };
            m_pendingCrossing = crossing;
        }
        m_swappedSkipLoading = false;
        GoThroughDoor(openCloseSelf, &hatch, &player, true);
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
        const auto& cfg = ConfigManager::GetSingleton().Get();
        if (!main || main->quitGame || main->resetGame) {
            g_passableRefs.Forget();
        }

        RE::TESObjectREFR* doorToClose = nullptr;
        bool               closeInstant = false;
        bool               playCloseSfx = false;
        bool               detachShipOnCancel = false;
        bool               holdEnded = false;
        bool               crosses = false;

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

        if (!playerOnThisSide || !shipStillLanded) {
            {
                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    detachShipOnCancel = m_walkThrough.isBoard;
                    holdEnded = true;
                    if (!shipStillLanded) {
                        doorToClose = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_walkThrough.doorFormId);
                        closeInstant = true;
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
                    ShutFarDoor(snap.linkedDoorFormId, "bay hold ended");
                    return;
                }
            }

            auto* const        doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(snap.doorFormId);
            RE::TESObjectCELL* destination = nullptr;
            const bool inspected = doorRef && doorRef == snap.doorRef && !doorRef->IsDisabled() && !doorRef->IsDeleted() &&
                                   Engine::ResolveBayDestination(*doorRef, destination);

            const bool shipSubMounted =
                snap.isBoard && inspected && destination && Engine::CellHasMountedSubScene(destination);
            const bool shipSubPending =
                snap.isBoard && !shipSubMounted && nextElapsedMs < kShipLoadTimeoutMs &&
                ShipSubSceneManager::GetSingleton().HasManagedSubSceneForCell(snap.destCellFormId);
            const bool destReady =
                inspected && (snap.isBoard ? (shipSubMounted || shipSubPending) : snap.destWorldSpaceFormId != 0u);

            const auto    openState = doorRef ? Engine::GetDoorOpenState(doorRef) : DoorOpenState::kNone;
            const auto    pPos = snap.isBoard ? KeepOnBayFloor(player, snap.frame) : player->GetPosition();
            BayHoldLimits limits{};
            if (cfg.ship.keepBayOpenWhileNearShip) {
                limits.cancelDistMeters = kBayKeepOpenRadiusMeters;
                limits.timeoutMs = std::numeric_limits<double>::infinity();
            }
            const auto step = EvaluateWalkThroughStep(
                snap.frame,
                Vec3{ pPos.x, pPos.y, pPos.z },
                openState,
                destReady,
                nextElapsedMs,
                limits);

            if (step.action == WalkThroughAction::kCommit) {
                if (openState == DoorOpenState::kOpen) {  // the player can also slip through while it still opens
                    g_openedDoors.RememberOpenPose(*doorRef);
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
                    crosses = true;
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
                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    m_walkThrough.lastTickMs = nowMs;
                    m_walkThrough.elapsedActiveMs = nextElapsedMs;
                }
            }
        }

        if (holdEnded) {
            ShutFarDoor(snap.linkedDoorFormId, "bay walk-through cancel");
            RestoreStroudBayHull("bay walk-through cancel");
        }
        if (detachShipOnCancel) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(
                snap.doorFormId, "bay walk-through cancel", true);
        }
        if (doorToClose) {
            if (closeInstant && playerOnThisSide) {
                MoveOutOfDoorway(*player, snap.frame);
            }
            ShutHeldDoor(doorToClose, closeInstant, playCloseSfx);
        }

        if (crosses) {
            if (ShouldDeferShipDetachOnExitReturn(cfg.ship, cfg.enabled, !snap.isBoard, snap.shipHandle)) {
                ShipSubSceneManager::GetSingleton().ArmDeferExitDetachForReturnBay(
                    snap.shipHandle, snap.shipFormId, snap.sourceCellFormId);
            }
            GoThroughDoor(snap.openCloseSelf, snap.doorRef, player, true);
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
            farDoor.state = g_openedDoors.Open(*door) ? kOpening : kHidden;
        } else if (elapsedMs - farDoor.openedMs >= kSettleMs) {
            // The game takes it for open either way, but it also has to look open from here.
            const float movedMeters = std::fabs(Engine::MeasureDoorPose(*door) - farDoor.shutPose);
            farDoor.state = movedMeters > kMovedMeters ? kOpen : kHidden;
            if (farDoor.state == kOpen) {
                g_openedDoors.RememberOpenPose(*door);
            }
            REX::INFO("[Ship] Bay FAR_DOOR_OPENED doorB=0x{:08X} afterMs={:.0f} movedMeters={:.2f}", doorFormId, elapsedMs, movedMeters);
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
        if (canBeOpen && doorB && !doorB->IsDisabled() && !doorB->IsDeleted() && g_openedDoors.Open(*doorB)) {
            (void)Engine::SetRefVisualHidden(doorB, false);
            if (doorA) {
                (void)g_openedDoors.Open(*doorA);
            }
            return true;
        }
        ShutFarDoor(crossing.doorBFormId, "arrival door stays shut");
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
        const auto& cfg = ConfigManager::GetSingleton().Get();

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

        if (!playerOnThisSide || !shipStillLanded) {
            std::scoped_lock lock{ m_stateMutex };
            if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                if (!shipStillLanded) {
                    doorToClose = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_arrivalDoor.doorFormId);
                    closeInstant = true;
                }
                detachShipOnClose = m_arrivalDoor.detachShipSubSceneOnClose;
                watchEnded = true;
                m_arrivalDoor = ArrivalDoorWatch{};
            }
        } else if (!main->isGameMenuPaused) {
            const double dt = (snap.lastTickMs > 0.0 && nowMs > snap.lastTickMs)
                                  ? (std::min)(nowMs - snap.lastTickMs, 250.0)
                                  : 0.0;
            const double nextElapsedMs = snap.elapsedActiveMs + dt;
            const auto   pPos = snap.isExterior ? KeepOnBayFloor(player, snap.flippedFrame) : player->GetPosition();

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
                if (ShouldAutoCloseArrivalDoor(
                        snap.doorPos,
                        Vec3{ pPos.x, pPos.y, pPos.z },
                        nextElapsedMs,
                        snap.effectiveCloseDistMeters,
                        snap.flippedFrame.atSeam,
                        cfg.ship.keepBayOpenWhileNearShip)) {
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
                REX::INFO("[Ship] Bay REVERSE_WALK_THROUGH dir={} doorB=0x{:08X} -> doorA=0x{:08X}",
                    wayBackBoards ? "BoardDoor" : "ExitDoor", snap.doorFormId, snap.partnerDoorFormId);
                m_swappedSkipLoading = false;
                GoThroughDoor(wayBack.openCloseSelf, wayBack.doorRef, player, true);
            }
            if (!readyToFire || !m_swappedSkipLoading) {
                AbandonCrossing("reverse arrival commit rejected");
            }
            return;
        }

        if (watchEnded) {
            ShutFarDoor(snap.partnerDoorFormId, "arrival Door B auto-close");
            RestoreStroudBayHull("arrival Door B auto-close");
            g_passableRefs.Remove(snap.doorFormId);
        }
        if (doorToClose) {
            if (closeInstant && playerOnThisSide) {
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
        ShutFarDoor(crossing->doorBFormId, reason);
        RestoreStroudBayHull(reason);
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
        const auto* const ui = RE::UI::GetSingleton();
        return !main || main->quitGame || main->resetGame || main->isGameMenuPaused ||
               Engine::ReadGlobalLoadingScreenActive() != 0u ||
               m_positionPlayerInFlight.load(std::memory_order_acquire) ||
               (ui && (ui->IsMenuOpen("LoadingMenu") || ui->IsMenuOpen("FaderMenu") || ui->IsMenuOpen("MainMenu")));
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
        const bool        playerInHatch = LadderHatch::IsPlayerOnTheWay();

        bool flushNow = false;
        {
            std::scoped_lock lock{ m_stateMutex };
            const bool doorwayActive = m_walkThrough.active || m_arrivalDoor.active || hatchOpen || DockedHatch::IsLidMoving();
            const bool playerInDoorway =
                playerInHatch || StepOutOfDoorway(GetOpenBayFrameLocked(), Vec3{ playerPos.x, playerPos.y, playerPos.z }).has_value();
            // A load or reset can have cancelled the request while we were sampling the engine.
            flushNow = m_deferredAutosave.TryBeginFlush(nowMs, doorwayActive, playerInDoorway, inMenuOrLoading, playerDead);
        }

        if (flushNow) {
            (void)Engine::QueueSaveLoadManagerAutosave(3u);
            REX::DEBUG("[SaveDefer] Flushed deferred bSaveOnTravel autosave");
        }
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

    void ShipTransitionController::SnapCloseAllOpenBayDoorsForSave(const char* reason)
    {
        RE::TESObjectREFR* doorA = nullptr;
        RE::TESObjectREFR* doorB = nullptr;
        std::uint32_t      farDoorOfA = 0u;
        std::uint32_t      farDoorOfB = 0u;
        {
            std::scoped_lock lock{ m_stateMutex };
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
        ShutFarDoor(farDoorOfA, reason);
        ShutFarDoor(farDoorOfB, reason);
        RestoreStroudBayHull(reason);
        SnapCloseDoorRef(doorA, true, false);
        SnapCloseDoorRef(doorB, true, false);
        if (auto* const dockingHatch = DockedHatch::SnapShut(reason)) {
            ShutHeldDoor(dockingHatch, true, false);
        }
        LadderHatch::SnapShut(reason);
    }

    // A struct inside the class, so that the hooks can use its private state.
    struct ShipTransitionController::Hooks
    {
        [[nodiscard]] static OpenBayDoors GetOpenBayDoors()
        {
            auto&            ctrl = GetSingleton();
            std::scoped_lock lock{ ctrl.m_stateMutex };
            OpenBayDoors     doors{};
            if (ctrl.m_walkThrough.active) {
                doors.ahead = ctrl.m_walkThrough.doorFormId;
                doors.aheadFarSide = ctrl.m_walkThrough.linkedDoorFormId;
            }
            if (ctrl.m_arrivalDoor.active) {
                doors.behind = ctrl.m_arrivalDoor.doorFormId;
                doors.behindFarSide = ctrl.m_arrivalDoor.partnerDoorFormId;
            }
            return doors;
        }

        // Using a door opens or shuts it before the game moves anyone but the player. That would shut a bay that the plugin
        // holds open, on either side. The game does not look at the door again after this, so it moves them all the same.
        struct ToggleUsedDoor
        {
            static void Modified(RE::TESObjectREFR* door, RE::TESObjectREFR* activator)
            {
                const bool isByOthers = activator && activator != RE::PlayerCharacter::GetSingleton();
                if (!isByOthers || (!GetOpenBayDoors().Contains(door->GetFormID()) && !LadderHatch::Holds(door->GetFormID()))) {
                    Original(door, activator);
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::DoorActivate), Engine::Offsets::kDoorActivateSetOpenStateCall, Modified };
        };

        struct DoorActivate
        {
            static bool Modified(void* doorBase, Engine::DoorActivateParamsView* params)
            {
                auto& ctrl = GetSingleton();
                auto* player = RE::PlayerCharacter::GetSingleton();
                auto* doorRef = params ? params->doorRef : nullptr;
                auto* activator = params ? params->activator : nullptr;

                // 1. Let others through a bay that is held open, except those who come along with the player.
                if (doorRef && activator && player && activator != player) {
                    const std::uint32_t doorId = doorRef->GetFormID();
                    if (const auto doors = GetOpenBayDoors(); doors.Contains(doorId)) {
                        const auto* const actor = activator->As<RE::Actor>();
                        const bool        isCompanion = actor && actor->boolBits.all(RE::Actor::BOOL_BITS::kPlayerTeammate);
                        const bool        isUsed = CanOthersPassOpenBay(doors, doorId, actor != nullptr, isCompanion) && Original(doorBase, params);
                        REX::DEBUG("[Ship] 0x{:08X} uses the open bay door 0x{:08X}: {}", activator->GetFormID(), doorId, isUsed);
                        return isUsed;
                    }
                    if (LadderHatch::Holds(doorId)) {
                        const bool isUsed = LadderHatch::CanOthersPass(doorId, *activator) && Original(doorBase, params);
                        REX::DEBUG("[Ladder] 0x{:08X} uses the open hatch 0x{:08X}: {}", activator->GetFormID(), doorId, isUsed);
                        return isUsed;
                    }
                }

                if (doorRef && player && activator == player &&
                    (LadderHatch::TryUse(*doorRef, *player) || DockedHatch::IsOpening(doorRef->GetFormID()))) {
                    return true;
                }

                // 2. Player re-activating an already-open bay Door A or arrival Door B closes it cleanly.
                if (doorRef && player && activator == player) {
                    const std::uint32_t doorId = doorRef->GetFormID();
                    bool                closedOpenBayDoor = false;
                    bool                wasDoorA = false;
                    bool                detachShip = false;
                    std::uint32_t       farDoorId = 0u;
                    {
                        std::scoped_lock lock{ ctrl.m_stateMutex };
                        if (ctrl.m_walkThrough.active && ctrl.m_walkThrough.doorFormId == doorId) {
                            wasDoorA = true;
                            closedOpenBayDoor = true;
                            farDoorId = ctrl.m_walkThrough.linkedDoorFormId;
                            detachShip = ctrl.m_walkThrough.isBoard;
                            ctrl.m_walkThrough = WalkThroughSession{};
                        } else if (ctrl.m_arrivalDoor.active && ctrl.m_arrivalDoor.doorFormId == doorId) {
                            closedOpenBayDoor = true;
                            farDoorId = ctrl.m_arrivalDoor.partnerDoorFormId;
                            detachShip = ctrl.m_arrivalDoor.detachShipSubSceneOnClose;
                            ctrl.m_arrivalDoor = ArrivalDoorWatch{};
                        } else if (ctrl.m_suppressedStaleHandleOpenDoorId == doorId) {
                            ctrl.m_suppressedStaleHandleOpenDoorId = 0u;
                            ctrl.m_suppressedStaleHandleOpenUntilMs = 0.0;
                        }
                    }
                    if (closedOpenBayDoor) {
                        const char* why = wasDoorA ? "player re-pressed bay Door A" : "player re-pressed bay Door B";
                        ShutFarDoor(farDoorId, why);
                        ctrl.RestoreStroudBayHull(why);
                        if (detachShip) {
                            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(doorId, why, true);
                        }
                        if (wasDoorA) {
                            ctrl.ShutHeldDoor(doorRef, false, true);
                        } else {
                            SnapCloseDoorRef(doorRef, false, true);
                        }
                        return true;
                    }
                }

                const bool activated = Original(doorBase, params);

                // 3. Early OPEN_HOLD on horizontal landing bay doors when Activate has them start to open. Docking hatches open
                // their lid.
                if (activated && doorRef && player && activator == player &&
                    Engine::GetDoorOpenState(doorRef) == DoorOpenState::kOpening) {
                    bool busy = false;
                    {
                        std::scoped_lock lock{ ctrl.m_stateMutex };
                        busy = ctrl.m_walkThrough.active;
                    }
                    if (!busy) {
                        Engine::DoorInfo info{};
                        if (Engine::InspectDoor(doorRef, info) &&
                            !ctrl.TryEnterBayWalkThroughHold(doorRef, info, player, Engine::NowMs())) {
                            DockedHatch::Open(info, *player);
                        }
                    }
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
                if (!doorRef || !player || activator != player) {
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
                    if (ctrl.m_walkThrough.active && ctrl.m_walkThrough.doorFormId == doorId) {
                        return;
                    }
                    if (ctrl.m_suppressedStaleHandleOpenDoorId == doorId && Engine::NowMs() < ctrl.m_suppressedStaleHandleOpenUntilMs) {
                        ctrl.m_suppressedStaleHandleOpenDoorId = 0u;
                        ctrl.m_suppressedStaleHandleOpenUntilMs = 0.0;
                        return;
                    }
                }

                ctrl.GoThroughDoor(self, doorRef, player, false);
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
                            const auto& cfg = ConfigManager::GetSingleton().Get();
                            auto*       doorRef = reinterpret_cast<RE::TESObjectREFR*>(
                                reinterpret_cast<std::uintptr_t>(holder) - Engine::Offsets::kRefrAnimGraphHolderOffset);
                            const auto  base = doorRef->GetBaseObject();
                            if (base && ShouldRedirectShipDoorAnimGraph(base->GetFormID(), cfg.enabled, cfg.ship.landedEnabled)) {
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

                    if (anyScopedNoFade && ConfigManager::GetSingleton().Get().preserveTravelAutosave &&
                        localReq->skipLoadingScreen != 0u && localReq->allowTravelAutosave == 0u) {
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
                            // would tip twice as far. MoveIntUpdateCamera sets where they look.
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
                        ctrl.SetStroudBayHullHidden(true);
                    } else {
                        ctrl.RestoreStroudBayHull("ship board arrival Door B stayed shut");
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
                    if (openedB) {
                        // Seen from outside the Stroud hull shell looks right again, but the way back in still leads through it.
                        ctrl.SetStroudBayHullHidden(false);
                    } else {
                        ctrl.RestoreStroudBayHull("ship exit arrival");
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

        struct MoveIntSwitchCell
        {
            static void Modified(void* tes, RE::TESObjectCELL* cell, RE::NiPoint3* pos, bool flag)
            {
#ifdef OSF_SHIP_PROFILE
                Bench::EndPart(Bench::Kind::kMoveToSwitch);
                const Bench::Scope switchTime{ Bench::Kind::kSwitchInterior };
#endif
                auto& ctrl = GetSingleton();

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
        struct FallToGround
        {
            static bool Modified(RE::Actor* actor)
            {
                if (g_passage == Passage::kWalk) {
                    return false;
                }
                const bool landed = Original(actor);
                return landed && g_passage != Passage::kClimb;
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
                    if (snapCopy.active) {
                        Engine::SetAimPitch(*player, snapCopy.crossing.aimPitch);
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
                    if (snapCopy.active && snapCopy.camSynced) {
                        (void)Engine::RestoreThirdPersonCameraAfterMoveInt(
                            snapCopy.crossing.camSnap, snapCopy.crossing.frame.deltaYawRad);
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
                ctrl.SnapCloseAllOpenBayDoorsForSave("SaveGuard");
                CompanionArrival::BringInNow();
                VisualSnap::GetSingleton().RestoreNow("SaveGuard");
                ShipSubSceneManager::GetSingleton().OnPreSave(Engine::NowMs(), "SaveGuard");
                return Original(mgr, saveFile, a3, a4);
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
                        GetSingleton().SnapCloseAllOpenBayDoorsForSave("external MoveTo");
                        CompanionArrival::Forget();
                        auto& shipMgr = ShipSubSceneManager::GetSingleton();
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
            Hooks::DoorActivate, Hooks::ToggleUsedDoor, Hooks::DoorHandleOpen, Hooks::AnimGraphInstantiate,
            Hooks::SwapTeleportRequest, Hooks::MainWaitPumpMessages, Hooks::MainUpdateStartLoadingScreen,
            Hooks::PositionPlayer<MainPositionPlayerCaller1, kMainCaller1PositionCall>,
            Hooks::PositionPlayer<MainPositionPlayerCaller2, kMainCaller2PositionCall>,
            Hooks::PosPlayerForceLoadExt, Hooks::MovePlayerToInteriorCell, Hooks::MovePlayerToExteriorWorldSpace,
            Hooks::EndLoadingScreen, Hooks::LoadScreenPlayerMoved,
            Hooks::MoveIntSwitchCell, Hooks::MoveIntFloorSnap<kMoveIntFloorSnapSetPosCall>, Hooks::MoveIntFloorSnap<kMoveIntFloorSnapSetPosCall2>,
            Hooks::FallToGround, Hooks::MoveIntUpdateCamera, Hooks::MoveIntResetCamRigidBody,
            Hooks::SaveInternal, Hooks::EvictDestroyCell, Hooks::CacheEvictUnload3D,
            Hooks::RefMoveTo<RefMoveToCaller1, kRefMoveToCall1>, Hooks::RefMoveTo<RefMoveToCaller2, kRefMoveToCall2>,
            Hooks::RefMoveTo<RefMoveToCallerConsole, kRefMoveToCallConsole>,
            Hooks::RefMoveTo<RefMoveToCallerTask1, kRefMoveToCallTask1>, Hooks::RefMoveTo<RefMoveToCallerTask2, kRefMoveToCallTask2>>();
    }

    void ShipTransitionController::GoThroughDoor(
        void* self, RE::TESObjectREFR* doorRef, RE::PlayerCharacter* player, bool walkThroughCommit)
    {
#ifdef OSF_SHIP_PROFILE
        const Bench::Scope openTime{ Bench::Kind::kOpen };
#endif
        Engine::DoorInfo info{};
        if (!Engine::InspectDoor(doorRef, info) || !info.teleportData) {
            Hooks::DoorHandleOpen::Original(self, doorRef, player);
            return;
        }

        // If HandleOpen fired directly on an eligible horizontal landing bay door (not yet in OPEN_HOLD), enter OPEN_HOLD.
        const double nowMs = Engine::NowMs();
        if (!walkThroughCommit && TryEnterBayWalkThroughHold(doorRef, info, player, nowMs)) {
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
        if (eval.isDocked && DockedHatch::HoldSwitch(info)) {
            return;
        }

        ShipSubSceneManager::GetSingleton().ArmTransition(eval.direction, nowMs);

        REX::INFO("[Ship] Door SEAMLESS dir={} door=0x{:08X} walkThroughCommit={}",
            ToString(eval.direction), doorRef->GetFormID(), walkThroughCommit);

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
        (void)Engine::SetPlayerPositionSafe(&player, target);
        if (isDoorBOpen) {
            KeepWalkingSpeed(crossing.velocity);
        } else {
            Engine::PlayDoorCloseSound(RE::TESForm::LookupByID<RE::TESObjectREFR>(crossing.doorBFormId));
        }
        REX::INFO("[Ship] Bay CROSSED dir={} atSeam={} target=({:.2f},{:.2f},{:.2f}) heading={:.2f} pushedMeters={:.2f} offTargetMeters={:.2f} walkingMps={:.2f}",
            crossing.isBoard ? "BoardDoor" : "ExitDoor", crossing.frame.atSeam, target.x, target.y, target.z,
            player.GetAngle().z, pushedMeters, player.GetPosition().GetDistance(target),
            std::hypot(crossing.velocity.x, crossing.velocity.y));
    }

    void ShipTransitionController::FinishHatchCrossing(RE::PlayerCharacter& player, const BayCrossing& crossing)
    {
        auto&      ships = ShipSubSceneManager::GetSingleton();
        const bool isInsideKept = !crossing.isBoard && ships.ConsumeExitReturnBayRetained();
        (void)Engine::SetPlayerPositionSafe(&player, ToNiPoint3(crossing.target));
        if (LadderHatch::OnCrossed(player, crossing.velocity.z, isInsideKept)) {
            (void)Engine::SetActorVelocity(player, crossing.velocity);  // being moved stops the player
            return;
        }
        // It had to shut, as for a save, so there is no shaft to carry on in.
        (void)Engine::SetPlayerPositionSafe(&player, ToNiPoint3(*crossing.hatchLanding));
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

        // Clean up any stale open walk-through / arrival door before entering the new cell
        std::uint32_t staleFarDoorOfA = 0u;
        std::uint32_t staleFarDoorOfB = 0u;
        bool          staleDetachShip = false;
        bool          staleBay = false;
        bool          walksThroughBay = false;
        std::uint32_t staleDoorACloseId = 0u;
        std::uint32_t staleDoorBCloseId = 0u;

        std::optional<CompanionEntrance> hatchEntrance;
        {
            std::scoped_lock lock{ m_stateMutex };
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
                if (m_pendingCrossing->hatchLanding) {
                    hatchEntrance = CompanionEntrance{ m_pendingCrossing->frame.doorBPos, *m_pendingCrossing->hatchLanding };
                }
            } else if (m_pendingCrossing && !m_pendingCrossing->hatchLanding) {
                staleDoorACloseId = m_pendingCrossing->doorAFormId;
                staleFarDoorOfA = m_pendingCrossing->doorBFormId;
                staleBay = true;
            }
            m_pendingCrossing.reset();
        }

        ShutFarDoor(staleFarDoorOfA, "PositionPlayer begin cleanup");
        ShutFarDoor(staleFarDoorOfB, "PositionPlayer begin cleanup");
        if (staleBay) {
            RestoreStroudBayHull("PositionPlayer begin cleanup");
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

        if (!hatchEntrance) {
            LadderHatch::SnapShut("the player leaves another way");
        }

        // Fast travel, a quest teleport and the like leave no use for a ship interior that is loaded ahead.
        if (!isSeamlessShip) {
            (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("non-ship PositionPlayer");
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
            if (walksThroughBay) {
                g_passage = hatchEntrance ? Passage::kClimb : Passage::kWalk;
            }
#ifdef OSF_SHIP_PROFILE
            const Bench::Scope engineTime{ Bench::Kind::kPositionEngine };
#endif
            result = original(player);
            g_passage = Passage::kNone;
        }

        m_shipExteriorExitInFlight.store(false, std::memory_order_release);
        m_seamlessShipInFlight.store(false, std::memory_order_release);
        m_positionPlayerInFlight.store(false, std::memory_order_release);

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

            if (auto* const depDoor =
                    m_swappedDoorFormId != 0u ? RE::TESForm::LookupByID<RE::TESObjectREFR>(m_swappedDoorFormId) : nullptr) {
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

            // Hold the bSaveOnTravel autosave back while a bay is open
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
                const Vec3  doorBPos = crossing.frame.doorBPos;
                const float arrDist = player->GetPosition().GetDistance(RE::NiPoint3{ doorBPos.x, doorBPos.y, doorBPos.z });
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
                m_arrivalDoor.doorPos = doorBPos;
                m_arrivalDoor.flippedFrame = FlipDoorwayFrame(crossing.frame);
                m_arrivalDoor.effectiveCloseDistMeters =
                    (std::max)(kArrivalDoorCloseDistMeters, arrDist + 0.90f);
                m_arrivalDoor.lastTickMs = endMs;
                m_arrivalDoor.elapsedActiveMs = 0.0;
            }
        } else {
            std::scoped_lock lock{ m_stateMutex };
            m_activeCommit = ActiveCommitContext{};
        }

        if (player && result) {
            DockedHatch::OnPlayerMoved(*player, isSeamlessShip);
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
