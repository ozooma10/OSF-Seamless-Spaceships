#include "ShipTransitionController.h"

#include "ArrivalWaits.h"
#include "CompanionArrival.h"
#include "Config.h"
#include "LightingBlend.h"
#include "Locomotion.h"
#include "ShipSubSceneManager.h"
#include "VisualSnap.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <utility>

namespace OSF::Seamless
{
    namespace
    {
        [[nodiscard]] float Dist3D(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
        {
            const float dx = a.x - b.x;
            const float dy = a.y - b.y;
            const float dz = a.z - b.z;
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }

        constexpr float         kDoorLeafClearMeters = 1.30f;
        constexpr double        kShipLoadTimeoutMs = 15000.0;  // seen: over 4 s on a PC that is busy with something else
        constexpr std::uint32_t kKeepSpeedMs = 250u;           // OSF Locomotion only needs the next frame it moves the player

        bool g_walksThrough{ false };  // while a move is one that the player makes on foot

        // After a move the game lets the player fall until they stand on something. Someone who walks through never counts as
        // landed, so the game itself puts them where they were meant to go, before it draws anything.
        struct FallToGround
        {
            static bool Modified(RE::Actor* actor)
            {
                const bool landed = Original(actor);
                return landed && !g_walksThrough;
            }

            static inline REL::Relocation<bool (*)(RE::Actor*)> Original;
        };

        [[nodiscard]] Vec3 ReadWalkingVelocity(const RE::PlayerCharacter* player)
        {
            Vec3 velocity = Engine::GetActorVelocity(*player).value_or(Vec3{});
            velocity.z = 0.0f;
            return velocity;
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
            g_passableRefs.Remove(doorRef->GetFormID());
            const std::uint8_t st = Engine::GetDoorOpenState(doorRef);
            if (st == 2u || st == 4u) {
                (void)Engine::ClearDoorAnimInProgress(doorRef);
            }
            if (st == 1u || st == 2u || instant) {
                (void)Engine::SetDoorOpenAnim(doorRef, false, instant);
                if (playSfx) {
                    (void)Engine::PlayDoorCloseSound(doorRef);
                }
            }
        }

        struct ScopedPostLoadBudget
        {
            RE::Setting* setting{ nullptr };
            float        savedValue{ 0.0f };
            bool         modified{ false };

            explicit ScopedPostLoadBudget(float overrideMs) noexcept
            {
                if (overrideMs < 0.0f) {
                    return;
                }
                setting = Engine::FindPapyrusPostLoadUpdateSetting();
                if (!setting) {
                    return;
                }
                savedValue = setting->GetFloat();
                if (overrideMs < savedValue) {
                    setting->SetFloat(overrideMs);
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

    void ShipTransitionController::OnPluginLoad(REL::Version runtimeVersion)
    {
        ConfigManager::GetSingleton().LoadFromPluginDirectory();

        m_hooks.runtimeVersionOk = (runtimeVersion == SFSE::RUNTIME_SF_1_16_244);
        if (!m_hooks.runtimeVersionOk) {
            REX::WARN("[OSF Seamless] Unsupported Starfield runtime {}.{}.{}.{} (target: 1.16.244.0). Failing closed.",
                runtimeVersion.major(), runtimeVersion.minor(), runtimeVersion.patch(), runtimeVersion.build());
            return;
        }

        InstallHooks();
    }

    void ShipTransitionController::InstallHooks()
    {
        auto& trampoline = REL::GetTrampoline();

        auto installCall = [&](const char* label, std::uint64_t callerId, std::ptrdiff_t offset,
                               std::uint64_t expectedTargetId, auto hookFn, auto& outOrig, bool& outFlag) {
            const auto     callsite = REL::ID(callerId).address() + static_cast<std::uintptr_t>(offset);
            const auto     expectedTarget = REL::ID(expectedTargetId).address();
            std::uintptr_t actualTarget = 0u;
            if (Engine::VerifyCallRel32(callsite, expectedTarget, actualTarget)) {
                outOrig = reinterpret_cast<std::decay_t<decltype(outOrig)>>(
                    trampoline.write_call<5>(callsite, hookFn));
                outFlag = (outOrig != nullptr);
            } else {
                REX::ERROR("[Hook] Verification FAILED for {} at RVA 0x{:X}: expected RVA 0x{:X}, got RVA 0x{:X}",
                    label, Engine::ToRva(callsite), Engine::ToRva(expectedTarget), Engine::ToRva(actualTarget));
                outFlag = false;
            }
        };

        auto installVfunc = [&](const char* label, std::uint64_t vtableId, std::size_t slot,
                                std::uint64_t expectedFnId, auto hookFn, auto& outOrig, bool& outFlag) {
            const auto     vtableAddr = REL::ID(vtableId).address();
            const auto     expectedFn = REL::ID(expectedFnId).address();
            std::uintptr_t actualFn = 0u;
            if (Engine::VerifyVtableSlot(vtableAddr, slot, expectedFn, actualFn)) {
                REL::Relocation<std::uintptr_t> vtbl{ vtableAddr };
                outOrig = reinterpret_cast<std::decay_t<decltype(outOrig)>>(
                    vtbl.write_vfunc(slot, hookFn));
                outFlag = (outOrig != nullptr);
            } else {
                REX::ERROR("[Hook] Verification FAILED for {} slot {}: expected RVA 0x{:X}, got RVA 0x{:X}",
                    label, slot, Engine::ToRva(expectedFn), Engine::ToRva(actualFn));
                outFlag = false;
            }
        };

        // 1. Helper verifications
        m_hooks.renderPumpVerified = Engine::VerifyCreationRendererEmptyFramePump();
        m_hooks.doorHelpersVerified = Engine::VerifyDoorOpenHelpers();
        m_hooks.doorLockHelperVerified = Engine::VerifyDoorLockHelper();
        m_hooks.doorAudioHelpersVerified = Engine::VerifyDoorAudioHelpers();
        m_hooks.visualHideHelpersVerified = Engine::VerifyVisualHideHelpers();
        m_hooks.havokHelpersVerified = Engine::VerifyHavokHelpers();
        m_hooks.movementHelpersVerified = Engine::VerifyPlayerMovementHelpers();

        // 2. Door & AnimGraph vfunc hooks
        installVfunc("Door::HandleOpen", Engine::IDs::DoorOpenCloseVtable, Engine::Offsets::kDoorHandleOpenVtableSlot,
            Engine::IDs::DoorHandleOpen, &ShipTransitionController::Hook_DoorHandleOpen,
            s_origHandleOpen, m_hooks.doorHandleOpenHooked);

        installVfunc("Door::Activate", Engine::IDs::DoorPrimaryVtable, Engine::Offsets::kDoorActivateVtableSlot,
            Engine::IDs::DoorActivate, &ShipTransitionController::Hook_DoorActivate,
            s_origDoorActivate, m_hooks.doorActivateHooked);

        installVfunc("AnimGraphComp::Instantiate", Engine::IDs::AnimGraphCompInterfaceVtable,
            Engine::Offsets::kAnimGraphCompInstantiateVtableSlot, Engine::IDs::AnimGraphCompInstantiate,
            &ShipTransitionController::Hook_AnimGraphInstantiate,
            s_origAnimGraphInstantiate, m_hooks.animGraphRedirectHooked);

        // 3. Teleport, PositionPlayer, RenderPump, and Flag Hygiene callsite hooks
        installCall("DoorTeleport->SwapTeleportRequest", Engine::IDs::DoorTeleport, Engine::Offsets::kDoorTeleportSwapCall,
            Engine::IDs::SwapTeleportRequest, &ShipTransitionController::Hook_SwapTeleportRequest,
            s_origSwapTeleportRequest, m_hooks.swapRequestHooked);

        installCall("MainUpdate->WaitPumpMessages", Engine::IDs::MainUpdate, Engine::Offsets::kMainUpdateWaitPumpCall,
            Engine::IDs::MainWaitPumpMessages, &ShipTransitionController::Hook_MainWaitPumpMessages,
            s_origMainWaitPumpMessages, m_hooks.mainUpdateWaitPumpHooked);

        installCall("MainUpdate->StartLoadingScreen", Engine::IDs::MainUpdate, Engine::Offsets::kMainUpdateStartLoadingCall,
            Engine::IDs::StartLoadingScreen, &ShipTransitionController::Hook_MainUpdateStartLoadingScreen,
            s_origMainUpdateStartLoading, m_hooks.mainUpdateStartLoadingHooked);

        installCall("MainCaller1->PositionPlayer", Engine::IDs::MainPositionPlayerCaller1, Engine::Offsets::kMainCaller1PositionCall,
            Engine::IDs::PositionPlayer, &ShipTransitionController::Hook_PositionPlayerCaller1,
            s_origPositionPlayer1, m_hooks.positionPlayerCaller1Hooked);

        installCall("MainCaller2->PositionPlayer", Engine::IDs::MainPositionPlayerCaller2, Engine::Offsets::kMainCaller2PositionCall,
            Engine::IDs::PositionPlayer, &ShipTransitionController::Hook_PositionPlayerCaller2,
            s_origPositionPlayer2, m_hooks.positionPlayerCaller2Hooked);

        installCall("PosPlayer->ForceLoadExt", Engine::IDs::PositionPlayer, Engine::Offsets::kPosPlayerForceLoadExtCall,
            Engine::IDs::PositionPlayer_ForceLoadingScreen, &ShipTransitionController::Hook_PosPlayerForceLoadExt,
            s_origPosPlayerForceLoadExt, m_hooks.posPlayerForceLoadHooked);

        installCall("PosPlayer->MovePlayerToInteriorCell", Engine::IDs::PositionPlayer, Engine::Offsets::kPosPlayerMoveInteriorCall,
            Engine::IDs::MovePlayerToInteriorCell, &ShipTransitionController::Hook_MovePlayerToInteriorCell,
            s_origMoveInterior, m_hooks.moveInteriorHooked);

        installCall("PosPlayer->MovePlayerToExteriorWorldSpace", Engine::IDs::PositionPlayer, Engine::Offsets::kPosPlayerMoveExteriorCall,
            Engine::IDs::MovePlayerToExteriorWorldSpace, &ShipTransitionController::Hook_MovePlayerToExteriorWorldSpace,
            s_origMoveExterior, m_hooks.moveExteriorHooked);

        installCall("PosPlayer->EndLoadingScreen", Engine::IDs::PositionPlayer, Engine::Offsets::kPosPlayerEndLoadingCall,
            Engine::IDs::EndLoadingScreen, &ShipTransitionController::Hook_EndLoadingScreen,
            s_origEndLoadingScreen, m_hooks.endLoadingHooked);

        installVfunc("LoadScreenRendering::PlayerMoved", Engine::IDs::LoadScreenRenderingMoveSinkVtable,
            Engine::Offsets::kLoadScreenPlayerMovedVtableSlot, Engine::IDs::LoadScreenRendering_PlayerMoved,
            &ShipTransitionController::Hook_LoadScreenPlayerMoved,
            s_origLoadScreenPlayerMoved, m_hooks.loadScreenPlayerMovedHooked);

        // 4. MovePlayerToInteriorCell sync ship PackIn guard & continuous camera/Z-snap hooks
        installCall("MoveInt->SwitchInteriorCell", Engine::IDs::MovePlayerToInteriorCell, Engine::Offsets::kMoveIntSwitchCellCall,
            Engine::IDs::SwitchInteriorCell, &ShipTransitionController::Hook_MoveIntSwitchCell,
            s_origMoveIntSwitchCell, m_hooks.moveIntSwitchCellHooked);

        installCall("MoveInt->FloorSnapSetPos", Engine::IDs::MovePlayerToInteriorCell, Engine::Offsets::kMoveIntFloorSnapSetPosCall,
            Engine::IDs::Actor_SetPosition, &ShipTransitionController::Hook_MoveIntFloorSnapSetPos,
            s_origMoveIntFloorSnapSetPos, m_hooks.moveIntFloorSnapHooked);

        installCall("MoveInt->FloorSnapSetPos2", Engine::IDs::MovePlayerToInteriorCell, Engine::Offsets::kMoveIntFloorSnapSetPosOffset2,
            Engine::IDs::Actor_SetPosition, &ShipTransitionController::Hook_MoveIntFloorSnapSetPos2,
            s_origMoveIntFloorSnapSetPos2, m_hooks.moveIntFloorSnap2Hooked);

        Engine::HookCall<FallToGround>(Engine::IDs::MovePlayerToInteriorCell, Engine::Offsets::kMoveIntFallToGroundCall,
            Engine::IDs::ActorFallToGround, "the player can land beside the spot they walk to");

        installCall("MoveInt->UpdateCamera", Engine::IDs::MovePlayerToInteriorCell, Engine::Offsets::kMoveIntUpdateCameraCall,
            Engine::IDs::PlayerUpdateCamera, &ShipTransitionController::Hook_MoveIntUpdateCamera,
            s_origMoveIntUpdateCamera, m_hooks.moveIntUpdateCameraHooked);

        installCall("MoveInt->ResetCamRigidBody", Engine::IDs::MovePlayerToInteriorCell, Engine::Offsets::kMoveIntResetCamRigidBodyCall,
            Engine::IDs::PlayerCameraResetRigidBody, &ShipTransitionController::Hook_MoveIntResetCamRigidBody,
            s_origMoveIntResetCamRigidBody, m_hooks.moveIntResetCamRigidBodyHooked);

        // 5. SaveGuard, cell eviction, and external RefMoveTo safety hooks
        installCall("SaveMgr->SaveInternal", Engine::IDs::SaveLoadManagerSave, Engine::Offsets::kSaveMgrSaveInternalCall,
            Engine::IDs::SaveLoadManagerSaveInternal, &ShipTransitionController::Hook_SaveInternal,
            s_origSaveInternal, m_hooks.saveInternalHooked);

        installCall("LoadedCellDB_Evict->DestroyCell", Engine::IDs::LoadedCellDB_Evict, Engine::Offsets::kLoadedCellDBEvictDestroyCall,
            Engine::IDs::TES_DestroyCell, &ShipTransitionController::Hook_EvictDestroyCell,
            s_origEvictDestroyCell, m_hooks.evictDestroyCellHooked);

        installCall("CacheEvictUnloadCell->Unload3D", Engine::IDs::CacheEvictUnloadCell, Engine::Offsets::kCacheEvictUnload3DCall,
            Engine::IDs::TESCell_Unload3D, &ShipTransitionController::Hook_CacheEvictUnload3D,
            s_origCacheEvictUnload3D, m_hooks.cacheEvictUnload3DHooked);

        {
            bool m1 = false, m2 = false, mC = false, mT1 = false, mT2 = false;
            installCall("RefMoveTo1", Engine::IDs::RefMoveToCaller1, Engine::Offsets::kRefMoveToCall1,
                Engine::IDs::RefMoveTo, &ShipTransitionController::Hook_RefMoveTo1, s_origRefMoveTo1, m1);
            installCall("RefMoveTo2", Engine::IDs::RefMoveToCaller2, Engine::Offsets::kRefMoveToCall2,
                Engine::IDs::RefMoveTo, &ShipTransitionController::Hook_RefMoveTo2, s_origRefMoveTo2, m2);
            installCall("RefMoveToConsole", Engine::IDs::RefMoveToCallerConsole, Engine::Offsets::kRefMoveToCallConsole,
                Engine::IDs::RefMoveTo, &ShipTransitionController::Hook_RefMoveToConsole, s_origRefMoveToConsole, mC);
            installCall("RefMoveToTask1", Engine::IDs::RefMoveToCallerTask1, Engine::Offsets::kRefMoveToCallTask1,
                Engine::IDs::RefMoveTo, &ShipTransitionController::Hook_RefMoveToTask1, s_origRefMoveToTask1, mT1);
            installCall("RefMoveToTask2", Engine::IDs::RefMoveToCallerTask2, Engine::Offsets::kRefMoveToCallTask2,
                Engine::IDs::RefMoveTo, &ShipTransitionController::Hook_RefMoveToTask2, s_origRefMoveToTask2, mT2);
            m_hooks.refMoveToGuardHooked = (m1 && m2 && mC && mT1 && mT2);
        }

        // 6. Subsystem hooks & verifications
        ShipSubSceneManager::GetSingleton().InstallHooks();
        VisualSnap::GetSingleton().VerifyBindings();
        LightingBlend::InstallHooks();
        ArrivalWaits::InstallHooks();
        CompanionArrival::InstallHooks();

        REX::INFO("[Hook] Summary: coreHealthy={} forceLoadExt={} saveGuard={} animGraph={} refMoveTo={} evict=({},{}) doorLock={} doorAudio={} havok={} movement={} floorSnap=({},{})",
            m_hooks.CoreHooksHealthy(),
            m_hooks.posPlayerForceLoadHooked,
            m_hooks.saveInternalHooked,
            m_hooks.animGraphRedirectHooked,
            m_hooks.refMoveToGuardHooked,
            m_hooks.evictDestroyCellHooked,
            m_hooks.cacheEvictUnload3DHooked,
            m_hooks.doorLockHelperVerified,
            m_hooks.doorAudioHelpersVerified,
            m_hooks.havokHelpersVerified,
            m_hooks.movementHelpersVerified,
            m_hooks.moveIntFloorSnapHooked,
            m_hooks.moveIntFloorSnap2Hooked);
    }

    void ShipTransitionController::OnDataLoaded()
    {
        if (!m_hooks.runtimeVersionOk) {
            return;
        }
        RegisterEventSinks();
    }

    void ShipTransitionController::RegisterEventSinks()
    {
        if (m_eventSinksRegistered) {
            return;
        }
        m_eventSinksRegistered = true;
        if (auto* ui = RE::UI::GetSingleton(); ui) {
            ui->RegisterSink(static_cast<RE::BSTEventSink<RE::MenuOpenCloseEvent>*>(this));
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
            m_pendingArrival = PendingArrivalOverride{};
            m_activeCommit = ActiveCommitContext{};
            m_arrivalDoor = ArrivalDoorWatch{};
            m_hiddenDoorParts = HiddenDoorParts{};
            m_deferredAutosave = DeferredTravelAutosaveState{};
            m_suppressedStaleHandleOpenDoorId = 0u;
            m_suppressedStaleHandleOpenUntilMs = 0.0;
        }
        m_openStroudBayHullFormId.store(0u, std::memory_order_release);
        g_passableRefs.Forget();
        VisualSnap::GetSingleton().RestoreNow(reason ? reason : "reset");
        LightingBlend::Stop();
        CompanionArrival::Forget();
        ShipSubSceneManager::GetSingleton().OnWorldTeardown(nowMs, reason ? reason : "reset");
    }

    void ShipTransitionController::OpenStroudBayHullNearDoor(
        RE::TESWorldSpace* ws,
        const Vec3&        extDoorPos,
        bool               viewedFromInside,
        const char*        reason)
    {
        if (!ws || !m_hooks.visualHideHelpersVerified) {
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
            const float d = Dist3D(ref->GetPosition(), origin);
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
        if (!doorRef || !player || !player->parentCell || !m_hooks.visualHideHelpersVerified ||
            !Engine::HasDoorAnimGraph(doorRef)) {
            return false;
        }

        const auto wtCtx = ShipSubSceneManager::GetSingleton().EvaluateWalkThroughForDoor(info, player);
        if (!wtCtx.eligible) {
            if (wtCtx.rejectReason != ShipWalkThroughRejectReason::kDisabledByConfig &&
                IsOpenableHorizontalShipDoor(info.baseFormId)) {
                LogBayHoldSkip(info, ToString(wtCtx.rejectReason));
            }
            return false;
        }

        void* const openCloseSelf = Engine::ResolveDoorOpenCloseSelf(doorRef);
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

        const std::uint8_t curState = Engine::GetDoorOpenState(doorRef);
        if (curState == 3u || curState == 4u) {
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

        const std::uint32_t hiddenDoorBId = TryHideRefById(linkedDoorId) ? linkedDoorId : 0u;
        OpenStroudBayHullNearDoor(
            wtCtx.isExit ? wtCtx.resolvedWs : player->parentCell->cellWorldspace,
            wtCtx.isExit ? frame.doorBPos : frame.doorAPos,
            wtCtx.isExit,
            wtCtx.isExit ? "ship exit OPEN_HOLD" : "ship board OPEN_HOLD");

        {
            std::scoped_lock lock{ m_stateMutex };
            m_walkThrough = WalkThroughSession{};
            m_walkThrough.active = true;
            m_walkThrough.openCloseSelf = openCloseSelf;
            m_walkThrough.doorRef = doorRef;
            m_walkThrough.doorFormId = info.doorFormId;
            m_walkThrough.linkedDoorFormId = linkedDoorId;
            m_walkThrough.hiddenDoorBFormId = hiddenDoorBId;
            m_walkThrough.sourceCellFormId = player->parentCell->GetFormID();
            m_walkThrough.sourceWorldSpaceFormId =
                (!player->parentCell->IsInterior() && player->parentCell->cellWorldspace)
                    ? player->parentCell->cellWorldspace->GetFormID()
                    : 0u;
            m_walkThrough.destCellFormId = info.destCellFormId;
            m_walkThrough.destWorldSpaceFormId = wtCtx.resolvedWs ? wtCtx.resolvedWs->GetFormID() : info.destWorldSpaceFormId;
            m_walkThrough.shipHandle = wtCtx.shipHandle;
            m_walkThrough.shipFormId = wtCtx.shipFormId;
            m_walkThrough.isBoard = wtCtx.isBoard;
            m_walkThrough.isExit = wtCtx.isExit;
            m_walkThrough.frame = frame;
            m_walkThrough.lastTickMs = nowMs;
            m_walkThrough.elapsedActiveMs = 0.0;
        }

        REX::INFO("[Ship] Bay OPEN_HOLD dir={} doorA=0x{:08X} doorB=0x{:08X} hiddenB=0x{:08X} ship=0x{:08X} atSeam={} crossAt=({:.2f},{:.2f},{:.2f})",
            wtCtx.isBoard ? "BoardDoor" : "ExitDoor", info.doorFormId, linkedDoorId, hiddenDoorBId, wtCtx.shipFormId,
            frame.atSeam, frame.doorAPos.x, frame.doorAPos.y, frame.doorAPos.z);
        return true;
    }

    void ShipTransitionController::OnFrame()
    {
        const double nowMs = Engine::NowMs();

        VisualSnap::GetSingleton().OnFrame();
        ServiceWalkThrough(nowMs);
        ServiceArrivalDoor(nowMs);
        ShowArrivalDoorOnceOpen();
        ServiceDeferredTravelAutosave(nowMs);
        if (CompanionArrival::IsWaiting() && !IsInMenuOrLoading()) {
            CompanionArrival::OnFrame(nowMs);
        }

        bool walkThroughBusy = false;
        {
            std::scoped_lock lock{ m_stateMutex };
            walkThroughBusy = m_walkThrough.active || m_arrivalDoor.active;
        }
        ShipSubSceneManager::GetSingleton().OnFrame(nowMs, walkThroughBusy);
    }

    void ShipTransitionController::ServiceWalkThrough(double nowMs)
    {
        auto* const main = RE::Main::GetSingleton();
        auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto  cfg = ConfigManager::GetSingleton().Snapshot();
        if (!main || main->quitGame || main->resetGame) {
            g_passableRefs.Forget();
        }

        struct FireCommit
        {
            bool               active{ false };
            void*              openCloseSelf{ nullptr };
            RE::TESObjectREFR* doorRef{ nullptr };
            bool               armDeferExitDetach{ false };
            std::uint32_t      shipHandle{ 0 };
            std::uint32_t      shipFormId{ 0 };
            std::uint32_t      shipCellFormId{ 0 };
        } fire{};

        RE::TESObjectREFR* doorToClose = nullptr;
        bool               closeInstant = false;
        bool               playCloseSfx = false;
        std::uint32_t      hiddenDoorBToRestore = 0u;
        bool               detachShipOnCancel = false;
        bool               holdEnded = false;

        WalkThroughSession snap{};
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_walkThrough.active) {
                return;
            }
            snap = m_walkThrough;
        }

        const bool shipStillLanded =
            snap.shipFormId == 0u || !Engine::IsShipBoardingHelpersVerified() ||
            [&]() {
                auto* shipRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(snap.shipFormId);
                return shipRef && !shipRef->IsDisabled() && !shipRef->IsDeleted() &&
                       Engine::IsSpaceshipRefLanded(shipRef) && !Engine::IsRefInSpace(shipRef, true);
            }();

        if (!main || main->quitGame || main->resetGame || !player || !player->parentCell ||
            player->parentCell->GetFormID() != snap.sourceCellFormId || !shipStillLanded) {
            {
                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    hiddenDoorBToRestore = m_walkThrough.hiddenDoorBFormId;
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

            // Opening the bay before its interior has loaded leaves the far door closed across the doorway.
            if (snap.hiddenDoorBFormId == 0u && TryHideRefById(snap.linkedDoorFormId)) {
                bool stillHeld = false;
                {
                    std::scoped_lock lock{ m_stateMutex };
                    stillHeld = m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId;
                    if (stillHeld) {
                        m_walkThrough.hiddenDoorBFormId = snap.linkedDoorFormId;
                    }
                }
                if (!stillHeld) {
                    RestoreHiddenRefById(snap.linkedDoorFormId, "bay hold ended");
                    return;
                }
                snap.hiddenDoorBFormId = snap.linkedDoorFormId;
                REX::INFO("[Ship] Bay FAR_DOOR_HIDDEN doorB=0x{:08X} afterMs={:.0f}", snap.hiddenDoorBFormId, nextElapsedMs);
            }

            auto* const      doorRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(snap.doorFormId);
            Engine::DoorInfo info{};
            const bool       inspected =
                (doorRef && doorRef == snap.doorRef && !doorRef->IsDisabled() && !doorRef->IsDeleted() &&
                 Engine::InspectDoor(doorRef, info));

            const bool shipSubMounted =
                snap.isBoard && inspected && info.destCell != nullptr &&
                Engine::CellHasMountedSubScene(info.destCell);
            const bool shipSubPending =
                snap.isBoard && !shipSubMounted && nextElapsedMs < kShipLoadTimeoutMs &&
                ShipSubSceneManager::GetSingleton().HasManagedSubSceneForCell(snap.destCellFormId);
            const bool destReady =
                snap.isExit
                    ? (inspected && snap.destWorldSpaceFormId != 0u)
                    : (inspected && (shipSubMounted || shipSubPending));

            const std::uint8_t openState = doorRef ? Engine::GetDoorOpenState(doorRef) : 0u;
            const auto         pPos = snap.isBoard ? KeepOnBayFloor(player, snap.frame) : player->GetPosition();
            WalkThroughConfig  wtCfg = cfg.walkThrough;
            if (cfg.ship.keepBayOpenWhileNearShip) {
                wtCfg.cancelDistMeters = (std::max)(wtCfg.cancelDistMeters, cfg.ship.bayKeepOpenRadiusMeters);
                wtCfg.timeoutMs = 1e9;
            }
            const auto step = EvaluateWalkThroughStep(
                snap.frame,
                Vec3{ pPos.x, pPos.y, pPos.z },
                openState,
                destReady,
                nextElapsedMs,
                wtCfg);

            if (step.action == WalkThroughAction::kCommit) {
                const auto  pRot = player->GetAngle();
                const float pPitch = Engine::GetActorPitch(player);
                const bool  arrivalDoorWillOpen =
                    snap.isBoard ||
                    ShouldDeferShipDetachOnExitReturn(
                        cfg.ship, cfg.enabled, snap.isExit,
                        ShipSubSceneManager::GetSingleton().GetStatus().switchExtDetachHooked,
                        snap.shipHandle);

                const auto arrival = ComputeContinuousArrival(
                    snap.frame,
                    Vec3{ pPos.x, pPos.y, pPos.z },
                    Vec3{ pPitch, pRot.y, pRot.z });
                const auto walkingVelocity = RotateVelocityXY(ReadWalkingVelocity(player), snap.frame.deltaYawRad);
                const auto camSnap = Engine::CaptureThirdPersonCameraSnapshot(player);

                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    m_pendingArrival = PendingArrivalOverride{};
                    m_pendingArrival.active = true;
                    m_pendingArrival.isBoard = snap.isBoard;
                    m_pendingArrival.isExit = snap.isExit;
                    m_pendingArrival.sourceDoorFormId = snap.doorFormId;
                    m_pendingArrival.linkedDoorFormId = snap.linkedDoorFormId;
                    m_pendingArrival.hiddenDoorBFormId = snap.hiddenDoorBFormId;
                    m_pendingArrival.sourceWorldSpaceFormId = snap.sourceWorldSpaceFormId;
                    m_pendingArrival.destCellFormId = snap.destCellFormId;
                    m_pendingArrival.shipHandle = snap.shipHandle;
                    m_pendingArrival.shipFormId = snap.shipFormId;
                    m_pendingArrival.position = arrival.position;
                    m_pendingArrival.rotation = arrival.rotation;
                    m_pendingArrival.walkingVelocity = walkingVelocity;
                    m_pendingArrival.frame = snap.frame;
                    m_pendingArrival.camSnap = camSnap;

                    fire.active = true;
                    fire.openCloseSelf = snap.openCloseSelf;
                    fire.doorRef = snap.doorRef;
                    if (snap.isExit && arrivalDoorWillOpen) {
                        fire.armDeferExitDetach = true;
                        fire.shipHandle = snap.shipHandle;
                        fire.shipFormId = snap.shipFormId;
                        fire.shipCellFormId = snap.sourceCellFormId;
                    }

                    m_walkThrough = WalkThroughSession{};
                }
            } else if (step.action == WalkThroughAction::kCancelAndCloseDoor ||
                       step.action == WalkThroughAction::kCancelKeepDoorState) {
                if (step.reason == WalkThroughCancelReason::kDestinationNotReady) {
                    REX::WARN("[Ship] Bay closes again, the other side was not ready after {:.0f} ms", nextElapsedMs);
                }
                std::scoped_lock lock{ m_stateMutex };
                if (m_walkThrough.active && m_walkThrough.doorFormId == snap.doorFormId) {
                    hiddenDoorBToRestore = m_walkThrough.hiddenDoorBFormId;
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

        if (hiddenDoorBToRestore != 0u) {
            RestoreHiddenRefById(hiddenDoorBToRestore, "bay walk-through cancel");
        }
        if (holdEnded) {
            RestoreStroudBayHull("bay walk-through cancel");
        }
        if (detachShipOnCancel) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(
                snap.doorFormId, "bay walk-through cancel", true);
        }
        if (doorToClose) {
            const std::uint8_t stBefore = Engine::GetDoorOpenState(doorToClose);
            if (stBefore == 2u) {
                (void)Engine::ClearDoorAnimInProgress(doorToClose);
                std::scoped_lock lock{ m_stateMutex };
                m_suppressedStaleHandleOpenDoorId = doorToClose->GetFormID();
                m_suppressedStaleHandleOpenUntilMs = nowMs + 3500.0;
            }
            SnapCloseDoorRef(doorToClose, closeInstant, playCloseSfx);
        }

        if (fire.active && fire.openCloseSelf && fire.doorRef && player) {
            if (fire.armDeferExitDetach) {
                ShipSubSceneManager::GetSingleton().ArmDeferExitDetachForReturnBay(
                    fire.shipHandle, fire.shipFormId, fire.shipCellFormId);
            }
            m_committingFromWalkThrough = true;
            Hook_DoorHandleOpen(fire.openCloseSelf, fire.doorRef, player);
            m_committingFromWalkThrough = false;
        }
    }

    bool ShipTransitionController::OpenArrivalDoor(RE::TESObjectREFR* door)
    {
        constexpr int kHiddenFrames = 2;

        if (!Engine::SetDoorOpenAnim(door, true, true)) {
            return false;
        }
        (void)g_passableRefs.Add(door);
        const HiddenDoorParts hidden{ door->GetFormID(), Engine::SetRefPartsHidden(door, true), kHiddenFrames };
        std::scoped_lock      lock{ m_stateMutex };
        m_hiddenDoorParts = hidden;
        return true;
    }

    void ShipTransitionController::ShowArrivalDoorOnceOpen()
    {
        HiddenDoorParts hidden{};
        {
            std::scoped_lock lock{ m_stateMutex };
            if (m_hiddenDoorParts.framesLeft == 0 || --m_hiddenDoorParts.framesLeft > 0) {
                return;
            }
            hidden = std::exchange(m_hiddenDoorParts, {});
        }
        const auto* const main = RE::Main::GetSingleton();
        auto* const       door = RE::TESForm::LookupByID<RE::TESObjectREFR>(hidden.doorFormId);
        if (main && !main->quitGame && !main->resetGame && door && !door->IsDisabled() && !door->IsDeleted()) {
            (void)Engine::SetRefPartsHidden(door, false, hidden.parts);
        }
    }

    void ShipTransitionController::ServiceArrivalDoor(double nowMs)
    {
        auto* const main = RE::Main::GetSingleton();
        auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto  cfg = ConfigManager::GetSingleton().Snapshot();

        ArrivalDoorWatch snap{};
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_arrivalDoor.active) {
                return;
            }
            snap = m_arrivalDoor;
        }

        const bool shipStillLanded =
            snap.shipFormId == 0u || !Engine::IsShipBoardingHelpersVerified() ||
            [&]() {
                auto* shipRef = RE::TESForm::LookupByID<RE::TESObjectREFR>(snap.shipFormId);
                return shipRef && !shipRef->IsDisabled() && !shipRef->IsDeleted() &&
                       Engine::IsSpaceshipRefLanded(shipRef) && !Engine::IsRefInSpace(shipRef, true);
            }();

        const bool playerLeftTarget =
            !main || main->quitGame || main->resetGame || !player || !player->parentCell || !shipStillLanded ||
            (snap.isExterior
                 ? (player->parentCell->IsInterior() || !player->parentCell->cellWorldspace ||
                    player->parentCell->cellWorldspace->GetFormID() != snap.worldSpaceFormId)
                 : (player->parentCell->GetFormID() != snap.cellFormId));

        RE::TESObjectREFR* doorToClose = nullptr;
        bool               closeInstant = false;
        std::uint32_t      hiddenPartnerToRestore = 0u;
        bool               detachShipOnClose = false;
        bool               allowDemoteOnClose = false;
        bool               watchEnded = false;

        struct ReverseCommit
        {
            bool               active{ false };
            bool               isBoard{ false };
            bool               isExit{ false };
            void*              openCloseSelf{ nullptr };
            RE::TESObjectREFR* doorRef{ nullptr };
            RE::TESObjectCELL* boardDestCell{ nullptr };
            bool               armDeferExitDetach{ false };
            std::uint32_t      shipHandle{ 0 };
            std::uint32_t      shipFormId{ 0 };
            std::uint32_t      shipCellFormId{ 0 };
        } revCommit{};

        if (playerLeftTarget) {
            std::scoped_lock lock{ m_stateMutex };
            if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                if (!shipStillLanded) {
                    doorToClose = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_arrivalDoor.doorFormId);
                    closeInstant = true;
                }
                hiddenPartnerToRestore = m_arrivalDoor.hiddenPartnerDoorFormId;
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
            // The player arrives inside the frame of a door that only just swung open. Once they are clear of it the leaf
            // is solid again, which is also what lets them press it shut.
            if (doorBRef && Dist3D(pPos, doorBRef->GetPosition()) > kDoorLeafClearMeters) {
                g_passableRefs.Remove(snap.doorFormId);
            }

            // 1. Bidirectional walk-through: walking back across an open arrival Door B commits seamlessly!
            if (doorBRef && !doorBRef->IsDisabled() && !doorBRef->IsDeleted() &&
                snap.flippedFrame.valid &&
                cfg.enabled && cfg.ship.landedEnabled && cfg.ship.horizontalBayWalkThrough &&
                !player->IsDead() && !Engine::IsPlayerInCombat(player) && !Engine::IsPlayerInDialogue() &&
                !(Engine::IsShipBoardingHelpersVerified() && Engine::IsPlayerInSpaceCombatSafe())) {
                Engine::DoorInfo revInfo{};
                const bool       inspected = Engine::InspectDoor(doorBRef, revInfo);
                const bool       revIsBoard = snap.isExterior;
                const bool       revIsExit = !snap.isExterior;
                const bool       destReady =
                    inspected &&
                    (revIsBoard
                         ? (revInfo.destCell != nullptr && Engine::CellHasMountedSubScene(revInfo.destCell))
                         : (snap.partnerWorldSpaceFormId != 0u));

                const std::uint8_t openState = Engine::GetDoorOpenState(doorBRef);
                const auto         ret = EvaluateArrivalDoorReturnWalk(
                    snap.flippedFrame,
                    Vec3{ pPos.x, pPos.y, pPos.z },
                    openState,
                    destReady,
                    nextElapsedMs,
                    snap.returnWalkArmed,
                    cfg.walkThrough);

                if (ret.commit) {
                    if (void* const openCloseSelf = Engine::ResolveDoorOpenCloseSelf(doorBRef); openCloseSelf) {
                        const auto  pRot = player->GetAngle();
                        const float pPitch = Engine::GetActorPitch(player);
                        const bool  arrivalDoorWillOpen =
                            revIsBoard ||
                            ShouldDeferShipDetachOnExitReturn(
                                cfg.ship, cfg.enabled, revIsExit,
                                ShipSubSceneManager::GetSingleton().GetStatus().switchExtDetachHooked,
                                snap.shipHandle);

                        const auto arrival = ComputeContinuousArrival(
                            snap.flippedFrame,
                            Vec3{ pPos.x, pPos.y, pPos.z },
                            Vec3{ pPitch, pRot.y, pRot.z });
                        const auto walkingVelocity = RotateVelocityXY(ReadWalkingVelocity(player), snap.flippedFrame.deltaYawRad);
                        const auto camSnap = Engine::CaptureThirdPersonCameraSnapshot(player);

                        std::scoped_lock lock{ m_stateMutex };
                        if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                            m_pendingArrival = PendingArrivalOverride{};
                            m_pendingArrival.active = true;
                            m_pendingArrival.isBoard = revIsBoard;
                            m_pendingArrival.isExit = revIsExit;
                            m_pendingArrival.sourceDoorFormId = snap.doorFormId;
                            m_pendingArrival.linkedDoorFormId = snap.partnerDoorFormId;
                            m_pendingArrival.hiddenDoorBFormId = snap.hiddenPartnerDoorFormId;
                            m_pendingArrival.sourceWorldSpaceFormId = snap.worldSpaceFormId;
                            m_pendingArrival.destCellFormId = revIsBoard ? revInfo.destCellFormId : 0u;
                            m_pendingArrival.shipHandle = snap.shipHandle;
                            m_pendingArrival.shipFormId = snap.shipFormId;
                            m_pendingArrival.position = arrival.position;
                            m_pendingArrival.rotation = arrival.rotation;
                            m_pendingArrival.walkingVelocity = walkingVelocity;
                            m_pendingArrival.frame = snap.flippedFrame;
                            m_pendingArrival.camSnap = camSnap;

                            revCommit.active = true;
                            revCommit.isBoard = revIsBoard;
                            revCommit.isExit = revIsExit;
                            revCommit.openCloseSelf = openCloseSelf;
                            revCommit.doorRef = doorBRef;
                            revCommit.boardDestCell = revIsBoard ? revInfo.destCell : nullptr;
                            if (revIsExit && arrivalDoorWillOpen) {
                                revCommit.armDeferExitDetach = true;
                                revCommit.shipHandle = snap.shipHandle;
                                revCommit.shipFormId = snap.shipFormId;
                                revCommit.shipCellFormId = snap.cellFormId;
                            }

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
            if (!revCommit.active) {
                if (ShouldAutoCloseArrivalDoor(
                        snap.doorPos,
                        Vec3{ pPos.x, pPos.y, pPos.z },
                        nextElapsedMs,
                        snap.effectiveCloseDistMeters,
                        snap.flippedFrame.atSeam,
                        cfg.walkThrough,
                        cfg.ship.keepBayOpenWhileNearShip,
                        cfg.ship.bayKeepOpenRadiusMeters)) {
                    std::scoped_lock lock{ m_stateMutex };
                    if (m_arrivalDoor.active && m_arrivalDoor.doorFormId == snap.doorFormId) {
                        doorToClose = doorBRef;
                        hiddenPartnerToRestore = m_arrivalDoor.hiddenPartnerDoorFormId;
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

        if (revCommit.active && revCommit.openCloseSelf && revCommit.doorRef && player) {
            bool readyToFire = true;
            if (revCommit.isBoard && revCommit.boardDestCell) {
                readyToFire = ShipSubSceneManager::GetSingleton().PromoteOrPreMountForBayHold(
                    snap.shipHandle, snap.shipFormId, revCommit.boardDestCell);
            }
            if (readyToFire) {
                if (revCommit.armDeferExitDetach) {
                    ShipSubSceneManager::GetSingleton().ArmDeferExitDetachForReturnBay(
                        revCommit.shipHandle, revCommit.shipFormId, revCommit.shipCellFormId);
                }
                REX::INFO("[Ship] Bay REVERSE_WALK_THROUGH dir={} doorB=0x{:08X} -> doorA=0x{:08X}",
                    revCommit.isBoard ? "BoardDoor" : "ExitDoor", snap.doorFormId, snap.partnerDoorFormId);
                m_swappedSkipLoading = false;
                m_committingFromWalkThrough = true;
                Hook_DoorHandleOpen(revCommit.openCloseSelf, revCommit.doorRef, player);
                m_committingFromWalkThrough = false;
            }
            if (!readyToFire || !m_swappedSkipLoading) {
                std::uint32_t leftoverHidden = 0u;
                {
                    std::scoped_lock lock{ m_stateMutex };
                    leftoverHidden = m_pendingArrival.hiddenDoorBFormId;
                    m_pendingArrival = PendingArrivalOverride{};
                }
                RestoreHiddenRefById(leftoverHidden, "reverse arrival commit rejected");
                RestoreStroudBayHull("reverse arrival commit rejected");
                if (revCommit.isBoard) {
                    (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(
                        snap.doorFormId, "reverse arrival commit rejected", true);
                }
                SnapCloseDoorRef(revCommit.doorRef, false, true);
            }
            return;
        }

        if (hiddenPartnerToRestore != 0u) {
            RestoreHiddenRefById(hiddenPartnerToRestore, "arrival Door B auto-close");
        }
        if (watchEnded) {
            RestoreStroudBayHull("arrival Door B auto-close");
            g_passableRefs.Remove(snap.doorFormId);
        }
        if (doorToClose) {
            SnapCloseDoorRef(doorToClose, closeInstant, !closeInstant);
        }
        if (detachShipOnClose) {
            (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(
                snap.doorFormId, "return bay Door B auto-close", allowDemoteOnClose);
        }
    }

    bool ShipTransitionController::IsInMenuOrLoading() const
    {
        const auto* const main = RE::Main::GetSingleton();
        const auto* const ui = RE::UI::GetSingleton();
        return !main || main->quitGame || main->resetGame || main->isGameMenuPaused ||
               Engine::ReadGlobalLoadingScreenActive() != 0u ||
               m_positionPlayerInFlight.load(std::memory_order_acquire) ||
               (ui && (ui->IsMenuOpen("LoadingMenu") || ui->IsMenuOpen("FaderMenu") || ui->IsMenuOpen("MainMenu")));
    }

    void ShipTransitionController::ServiceDeferredTravelAutosave(double nowMs)
    {
        const auto        cfg = ConfigManager::GetSingleton().Snapshot();
        const auto* const player = RE::PlayerCharacter::GetSingleton();
        const bool        inMenuOrLoading = IsInMenuOrLoading();
        const bool        playerDead = (!player || player->IsDead());

        bool flushNow = false;
        {
            std::scoped_lock lock{ m_stateMutex };
            if (!m_deferredAutosave.pending) {
                return;
            }
            const bool doorwayActive = m_walkThrough.active || m_arrivalDoor.active;
            if (doorwayActive) {
                m_deferredAutosave.doorwayClearSinceMs = 0.0;
            } else if (m_deferredAutosave.doorwayClearSinceMs <= 0.0) {
                m_deferredAutosave.doorwayClearSinceMs = nowMs;
            }
            const double msSinceClear =
                (!doorwayActive && m_deferredAutosave.doorwayClearSinceMs > 0.0)
                    ? (nowMs - m_deferredAutosave.doorwayClearSinceMs)
                    : 0.0;
            const double totalElapsed = nowMs - m_deferredAutosave.armedAtMs;
            if (EvaluateDeferredTravelAutosave(
                    cfg.deferTravelAutosaveAtDoorway, doorwayActive, msSinceClear,
                    totalElapsed, inMenuOrLoading, playerDead) == DeferredTravelAutosaveAction::kFlushNow) {
                m_deferredAutosave.pending = false;
                m_deferredAutosave.flushingNow = true;
                flushNow = true;
            }
        }

        if (flushNow) {
            (void)Engine::QueueSaveLoadManagerAutosave(3u);
            REX::DEBUG("[SaveDefer] Flushed deferred bSaveOnTravel autosave");
        }
    }

    void ShipTransitionController::StepOutOfOpenBay()
    {
        DoorwayFrame frame{};
        {
            std::scoped_lock lock{ m_stateMutex };
            frame = m_walkThrough.active ? m_walkThrough.frame : m_arrivalDoor.active ? m_arrivalDoor.flippedFrame : DoorwayFrame{};
        }
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (!player || !frame.valid) {
            return;
        }
        const auto pos = player->GetPosition();
        if (const auto clear = StepOutOfDoorway(frame, Vec3{ pos.x, pos.y, pos.z }, ConfigManager::GetSingleton().Snapshot().walkThrough)) {
            (void)Engine::SetPlayerPositionSafe(player, RE::NiPoint3{ clear->x, clear->y, clear->z });
        }
    }

    void ShipTransitionController::SnapCloseAllOpenBayDoorsForSave(const char* reason)
    {
        RE::TESObjectREFR* doorA = nullptr;
        RE::TESObjectREFR* doorB = nullptr;
        std::uint32_t      hiddenDoorB = 0u;
        std::uint32_t      hiddenPartner = 0u;
        {
            std::scoped_lock lock{ m_stateMutex };
            if (m_walkThrough.active) {
                doorA = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_walkThrough.doorFormId);
                hiddenDoorB = m_walkThrough.hiddenDoorBFormId;
                m_walkThrough = WalkThroughSession{};
            }
            if (m_arrivalDoor.active) {
                doorB = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_arrivalDoor.doorFormId);
                hiddenPartner = m_arrivalDoor.hiddenPartnerDoorFormId;
                m_arrivalDoor = ArrivalDoorWatch{};
            }
            m_deferredAutosave.flushingNow = false;
        }
        RestoreHiddenRefById(hiddenDoorB, reason);
        RestoreHiddenRefById(hiddenPartner, reason);
        RestoreStroudBayHull(reason);
        SnapCloseDoorRef(doorA, true, false);
        SnapCloseDoorRef(doorB, true, false);
    }

    bool ShipTransitionController::Hook_DoorActivate(
        void*                         doorBase,
        Engine::DoorActivateParamsView* params)
    {
        auto& ctrl = GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* doorRef = (params && Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(params), sizeof(Engine::DoorActivateParamsView)))
                            ? params->doorRef
                            : nullptr;
        auto* activator = (params && Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(params), sizeof(Engine::DoorActivateParamsView)))
                              ? params->activator
                              : nullptr;

        // 1. Suppress NPC activation of bay doors currently held open for walk-through or return view.
        if (doorRef && activator && player && activator != player) {
            std::scoped_lock lock{ ctrl.m_stateMutex };
            if (ShouldSuppressNpcDoorActivate(
                    doorRef->GetFormID(),
                    ctrl.m_walkThrough.active, ctrl.m_walkThrough.doorFormId, ctrl.m_walkThrough.linkedDoorFormId,
                    ctrl.m_arrivalDoor.active, ctrl.m_arrivalDoor.doorFormId)) {
                return false;
            }
        }

        // 2. Player re-activating an already-open bay Door A or arrival Door B closes it cleanly.
        if (doorRef && player && activator == player) {
            const std::uint32_t doorId = doorRef->GetFormID();
            bool                closedOpenBayDoor = false;
            bool                wasDoorA = false;
            bool                detachShip = false;
            std::uint32_t       hiddenRefToRestore = 0u;
            {
                std::scoped_lock lock{ ctrl.m_stateMutex };
                if (ctrl.m_walkThrough.active && ctrl.m_walkThrough.doorFormId == doorId) {
                    wasDoorA = true;
                    closedOpenBayDoor = true;
                    hiddenRefToRestore = ctrl.m_walkThrough.hiddenDoorBFormId;
                    detachShip = ctrl.m_walkThrough.isBoard;
                    ctrl.m_walkThrough = WalkThroughSession{};
                } else if (ctrl.m_arrivalDoor.active && ctrl.m_arrivalDoor.doorFormId == doorId) {
                    closedOpenBayDoor = true;
                    hiddenRefToRestore = ctrl.m_arrivalDoor.hiddenPartnerDoorFormId;
                    detachShip = ctrl.m_arrivalDoor.detachShipSubSceneOnClose;
                    ctrl.m_arrivalDoor = ArrivalDoorWatch{};
                } else if (ctrl.m_suppressedStaleHandleOpenDoorId == doorId) {
                    ctrl.m_suppressedStaleHandleOpenDoorId = 0u;
                    ctrl.m_suppressedStaleHandleOpenUntilMs = 0.0;
                }
            }
            if (closedOpenBayDoor) {
                const char* why = wasDoorA ? "player re-pressed bay Door A" : "player re-pressed bay Door B";
                RestoreHiddenRefById(hiddenRefToRestore, why);
                ctrl.RestoreStroudBayHull(why);
                if (detachShip) {
                    (void)ShipSubSceneManager::GetSingleton().DemoteToApproachOrDetach(doorId, why, true);
                }
                const std::uint8_t stBefore = Engine::GetDoorOpenState(doorRef);
                if (wasDoorA && stBefore == 2u) {
                    (void)Engine::ClearDoorAnimInProgress(doorRef);
                    std::scoped_lock lock{ ctrl.m_stateMutex };
                    ctrl.m_suppressedStaleHandleOpenDoorId = doorId;
                    ctrl.m_suppressedStaleHandleOpenUntilMs = Engine::NowMs() + 3500.0;
                }
                SnapCloseDoorRef(doorRef, false, true);
                return true;
            }
        }

        const bool activated = s_origDoorActivate(doorBase, params);

        // 3. Early OPEN_HOLD on horizontal landing bay doors when Activate launches async open (state == 2).
        if (activated && doorRef && player && activator == player &&
            Engine::GetDoorOpenState(doorRef) == 2u) {
            bool busy = false;
            {
                std::scoped_lock lock{ ctrl.m_stateMutex };
                busy = ctrl.m_walkThrough.active;
            }
            if (!busy) {
                Engine::DoorInfo info{};
                if (Engine::InspectDoor(doorRef, info)) {
                    (void)ctrl.TryEnterBayWalkThroughHold(doorRef, info, player, Engine::NowMs());
                }
            }
        }

        return activated;
    }

    void ShipTransitionController::Hook_DoorHandleOpen(
        void*              self,
        RE::TESObjectREFR* doorRef,
        RE::TESObjectREFR* activator)
    {
        auto& ctrl = GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!doorRef || !player || activator != player) {
            s_origHandleOpen(self, doorRef, activator);
            return;
        }

        const std::uint32_t doorId = doorRef->GetFormID();
        const double        nowMs = Engine::NowMs();

        // Suppress stale async HandleOpen callbacks from an open door we already cancelled or are holding open.
        if (!ctrl.m_committingFromWalkThrough) {
            std::scoped_lock lock{ ctrl.m_stateMutex };
            if (ctrl.m_walkThrough.active && ctrl.m_walkThrough.doorFormId == doorId) {
                return;
            }
            if (ctrl.m_suppressedStaleHandleOpenDoorId == doorId && nowMs < ctrl.m_suppressedStaleHandleOpenUntilMs) {
                ctrl.m_suppressedStaleHandleOpenDoorId = 0u;
                ctrl.m_suppressedStaleHandleOpenUntilMs = 0.0;
                return;
            }
        }

        Engine::DoorInfo info{};
        if (!Engine::InspectDoor(doorRef, info) || !info.teleportData) {
            s_origHandleOpen(self, doorRef, activator);
            return;
        }

        // If HandleOpen fired directly on an eligible horizontal landing bay door (not yet in OPEN_HOLD), enter OPEN_HOLD.
        if (!ctrl.m_committingFromWalkThrough &&
            ctrl.TryEnterBayWalkThroughHold(doorRef, info, player, nowMs)) {
            return;
        }

        const auto cfg = ConfigManager::GetSingleton().Snapshot();
        const auto eval = ShipSubSceneManager::GetSingleton().EvaluateDoorTransition(info, player);
        if (!eval.isShipCandidate || !eval.eligible) {
            s_origHandleOpen(self, doorRef, activator);
            return;
        }

        auto armKind = ShipSubSceneManager::ArmedKind::kNone;
        switch (eval.direction) {
        case ShipTransitionDirection::kBoardDoor:
            armKind = ShipSubSceneManager::ArmedKind::kLandedDoorBoard;
            break;
        case ShipTransitionDirection::kExitDoor:
            armKind = ShipSubSceneManager::ArmedKind::kLandedDoorExit;
            break;
        case ShipTransitionDirection::kDockedBoardDoor:
            armKind = ShipSubSceneManager::ArmedKind::kDockedDoorBoard;
            break;
        case ShipTransitionDirection::kDockedReturnDoor:
            armKind = ShipSubSceneManager::ArmedKind::kDockedDoorReturn;
            break;
        default:
            break;
        }

        struct ScopedNoFadeFlag
        {
            ShipTransitionController& ctrlRef;
            std::uint8_t*             flagsPtr;
            std::uint8_t              origFlags;

            ScopedNoFadeFlag(ShipTransitionController& c, std::uint8_t* ptr, bool preserveAutosave) noexcept
                : ctrlRef(c)
                , flagsPtr(ptr)
                , origFlags(*ptr)
            {
                *flagsPtr = static_cast<std::uint8_t>(origFlags | Engine::kTeleportFlagNoFade);
                ctrlRef.m_inScopedNoFadeActivation = true;
                ctrlRef.m_scopedPreserveAutosave = preserveAutosave;
            }

            ~ScopedNoFadeFlag() noexcept
            {
                *flagsPtr = origFlags;
                ctrlRef.m_inScopedNoFadeActivation = false;
            }
        };

        ShipSubSceneManager::GetSingleton().ArmForDoorTransition(armKind, nowMs);
        if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() == 0u) {
            Engine::WriteGlobalSkipLoadingScreen(1u);
        }

        REX::INFO("[Ship] Door SEAMLESS dir={} door=0x{:08X} walkThroughCommit={}",
            ToString(eval.direction), doorId, ctrl.m_committingFromWalkThrough);

        ScopedNoFadeFlag noFadeGuard{ ctrl, &info.teleportData->flags, cfg.preserveTravelAutosave };
        s_origHandleOpen(self, doorRef, activator);
    }

    bool ShipTransitionController::Hook_AnimGraphInstantiate(
        void* comp,
        void* holder,
        void* outGraphPtr,
        void* outGraphPath,
        void* cachedHandles)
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

        if (comp && holder &&
            Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(comp), sizeof(IAnimGraphComponentView)) &&
            Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(holder), sizeof(std::uintptr_t))) {
            const auto* src = reinterpret_cast<const IAnimGraphComponentView*>(comp);
            const char* pathStr = src->graphPath.c_str();
            const char* redirected = (pathStr && pathStr[0] != '\0') ? ResolveRedirectedShipDoorGraphPath(pathStr) : nullptr;
            if (redirected != nullptr) {
                const auto        holderVtbl = *reinterpret_cast<const std::uintptr_t*>(holder);
                static const auto kRefrHolderVtbl = REL::ID(Engine::IDs::RefrAnimGraphHolderVtable).address();
                if (holderVtbl == kRefrHolderVtbl) {
                    const auto cfg = ConfigManager::GetSingleton().Snapshot();
                    auto*      doorRef = reinterpret_cast<RE::TESObjectREFR*>(
                        reinterpret_cast<std::uintptr_t>(holder) - Engine::Offsets::kRefrAnimGraphHolderOffset);
                    const auto base = doorRef->GetBaseObject();
                    if (base && ShouldRedirectShipDoorAnimGraph(base->GetFormID(), cfg.enabled, cfg.ship.landedEnabled)) {
                        IAnimGraphComponentView copy = *src;
                        copy.graphPath = RE::BSFixedString{ redirected };
                        return s_origAnimGraphInstantiate(&copy, holder, outGraphPtr, outGraphPath, cachedHandles);
                    }
                }
            }
        }
        return s_origAnimGraphInstantiate(comp, holder, outGraphPtr, outGraphPath, cachedHandles);
    }

    void ShipTransitionController::Hook_SwapTeleportRequest(
        void*                        playerSlot,
        Engine::TeleportRequestView* localReq)
    {
        auto& ctrl = GetSingleton();

        if (localReq && Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(localReq), sizeof(Engine::TeleportRequestView))) {
            std::uint32_t scopedDockedDoorId = 0u;
            bool          scopedDockedAutosave = true;
            const bool    scopedDocked = ShipSubSceneManager::GetSingleton().IsScopedDockedCockpitActive(
                scopedDockedDoorId, scopedDockedAutosave);
            const bool anyScopedNoFade = ctrl.m_inScopedNoFadeActivation || scopedDocked;
            const bool anyPreserveAutosave = ctrl.m_inScopedNoFadeActivation ? ctrl.m_scopedPreserveAutosave : scopedDockedAutosave;

            if (anyScopedNoFade && anyPreserveAutosave &&
                localReq->skipLoadingScreen != 0u && localReq->allowTravelAutosave == 0u) {
                localReq->allowTravelAutosave = 1u;
            }

            // Someone who walks through a bay carries on from where they are.
            if (ctrl.m_inScopedNoFadeActivation && localReq->skipLoadingScreen != 0u) {
                std::scoped_lock lock{ ctrl.m_stateMutex };
                if (ctrl.m_pendingArrival.active &&
                    (localReq->sourceDoorRef == nullptr ||
                     localReq->sourceDoorRef->GetFormID() == ctrl.m_pendingArrival.sourceDoorFormId)) {
                    localReq->position = RE::NiPoint3{
                        ctrl.m_pendingArrival.position.x,
                        ctrl.m_pendingArrival.position.y,
                        ctrl.m_pendingArrival.position.z
                    };
                    localReq->rotation = RE::NiPoint3{
                        ctrl.m_pendingArrival.rotation.x,
                        ctrl.m_pendingArrival.rotation.y,
                        ctrl.m_pendingArrival.rotation.z
                    };
                }
            }

            ctrl.m_swappedDoorFormId = localReq->sourceDoorRef ? localReq->sourceDoorRef->GetFormID() : scopedDockedDoorId;
            ctrl.m_swappedSkipLoading = (localReq->skipLoadingScreen != 0u);
        }

        s_origSwapTeleportRequest(playerSlot, localReq);
    }

    void ShipTransitionController::Hook_MainWaitPumpMessages()
    {
        s_origMainWaitPumpMessages();

        auto& ctrl = GetSingleton();
        if (!ctrl.m_positionPlayerInFlight.load(std::memory_order_acquire) || !ctrl.m_hooks.renderPumpVerified) {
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

    void ShipTransitionController::Hook_MainUpdateStartLoadingScreen(
        void*         a1,
        bool          a2,
        std::uint32_t a3,
        bool          a4,
        bool          a5)
    {
        const bool skipActiveBefore =
            (Engine::ReadGlobalSkipLoadingScreen() != 0u && Engine::ReadGlobalLoadingScreenActive() == 0u);
        s_origMainUpdateStartLoading(a1, a2, a3, a4, a5);

        if (skipActiveBefore && Engine::ReadGlobalLoadingScreenActive() == 0u) {
            if (Engine::ReadGlobalLoadingMenuSpinnerOnly() != 0u) {
                Engine::WriteGlobalLoadingMenuSpinnerOnly(0u);
            }
            if (Engine::ReadGlobalAllowDeferredHavokAdd() == 0u) {
                Engine::WriteGlobalAllowDeferredHavokAdd(1u);
            }
        }
    }

    bool ShipTransitionController::Hook_PositionPlayerCaller1(RE::PlayerCharacter* player)
    {
        return GetSingleton().HandlePositionPlayer(player, s_origPositionPlayer1, "MainCaller1");
    }

    bool ShipTransitionController::Hook_PositionPlayerCaller2(RE::PlayerCharacter* player)
    {
        return GetSingleton().HandlePositionPlayer(player, s_origPositionPlayer2, "MainCaller2");
    }

    void ShipTransitionController::Hook_PosPlayerForceLoadExt(Engine::ForceLoadingScreenCtx* ctx)
    {
        auto& ctrl = GetSingleton();
        if (ctrl.m_shipExteriorExitInFlight.load(std::memory_order_acquire) &&
            ctx != nullptr &&
            Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(ctx), sizeof(Engine::ForceLoadingScreenCtx)) &&
            ctx->localReq != nullptr &&
            Engine::ProbeReadable(reinterpret_cast<std::uintptr_t>(ctx->localReq), sizeof(Engine::TeleportRequestView)) &&
            ctx->localReq->skipLoadingScreen != 0u &&
            ctx->localReq->interiorCell == nullptr) {
            Engine::WriteGlobalSkipLoadingScreen(1u);
            ctrl.m_raisedSkipInForceLoad = true;
            ctrl.m_forceLoadBypassed = true;
            return;
        }
        s_origPosPlayerForceLoadExt(ctx);
    }

    bool ShipTransitionController::HandlePositionPlayer(
        RE::PlayerCharacter* player,
        bool (*origFn)(RE::PlayerCharacter*),
        const char*)
    {
        const double startMs = Engine::NowMs();
        const auto   cfg = ConfigManager::GetSingleton().Snapshot();

        ShipSubSceneManager::ArmedKind armedKind = ShipSubSceneManager::ArmedKind::kNone;
        const bool isSeamlessShip = ShipSubSceneManager::GetSingleton().ConsumeArmedForPositionPlayer(armedKind);
        const bool isLandedExit =
            (armedKind == ShipSubSceneManager::ArmedKind::kLandedDoorExit ||
             armedKind == ShipSubSceneManager::ArmedKind::kLandedCockpitExit);
        const bool hadAutosaveBefore = Engine::IsSaveLoadManagerAutosavePending();

        // Clean up any stale open walk-through / arrival door before entering the new cell
        std::uint32_t staleHiddenDoorB = 0u;
        std::uint32_t staleHiddenPartner = 0u;
        bool          staleDetachShip = false;
        bool          staleBay = false;
        bool          walksThroughBay = false;
        std::uint32_t staleDoorBCloseId = 0u;
        {
            std::scoped_lock lock{ m_stateMutex };
            if (m_walkThrough.active) {
                staleHiddenDoorB = m_walkThrough.hiddenDoorBFormId;
                staleDetachShip = m_walkThrough.isBoard && !isSeamlessShip;
                staleBay = true;
                m_walkThrough = WalkThroughSession{};
            }
            if (m_arrivalDoor.active) {
                staleDoorBCloseId = m_arrivalDoor.doorFormId;
                staleHiddenPartner = m_arrivalDoor.hiddenPartnerDoorFormId;
                staleDetachShip = staleDetachShip || (m_arrivalDoor.detachShipSubSceneOnClose && !isSeamlessShip);
                staleBay = true;
                m_arrivalDoor = ArrivalDoorWatch{};
            }

            m_activeCommit = ActiveCommitContext{};
            if (isSeamlessShip && m_pendingArrival.active) {
                walksThroughBay = true;
                m_activeCommit.active = true;
                m_activeCommit.isBoard = m_pendingArrival.isBoard;
                m_activeCommit.isExit = m_pendingArrival.isExit;
                m_activeCommit.doorAFormId = m_pendingArrival.sourceDoorFormId;
                m_activeCommit.doorBFormId = m_pendingArrival.linkedDoorFormId;
                m_activeCommit.hiddenDoorBFormId = m_pendingArrival.hiddenDoorBFormId;
                m_activeCommit.sourceWorldSpaceFormId = m_pendingArrival.sourceWorldSpaceFormId;
                m_activeCommit.destCellFormId = m_pendingArrival.destCellFormId;
                m_activeCommit.shipHandle = m_pendingArrival.shipHandle;
                m_activeCommit.shipFormId = m_pendingArrival.shipFormId;
                m_activeCommit.target = m_pendingArrival.position;
                m_activeCommit.walkingVelocity = m_pendingArrival.walkingVelocity;
                m_activeCommit.frame = m_pendingArrival.frame;
                m_activeCommit.camSnap = m_pendingArrival.camSnap;
            } else if (m_pendingArrival.active) {
                staleHiddenDoorB = m_pendingArrival.hiddenDoorBFormId;
                staleBay = true;
            }
            m_pendingArrival = PendingArrivalOverride{};
        }

        RestoreHiddenRefById(staleHiddenDoorB, "PositionPlayer begin cleanup");
        RestoreHiddenRefById(staleHiddenPartner, "PositionPlayer begin cleanup");
        if (staleBay) {
            RestoreStroudBayHull("PositionPlayer begin cleanup");
        }
        if (staleDoorBCloseId != 0u) {
            SnapCloseDoorRef(RE::TESForm::LookupByID<RE::TESObjectREFR>(staleDoorBCloseId), true, false);
        }
        if (staleDetachShip) {
            (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("PositionPlayer begin cleanup");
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
            ScopedPostLoadBudget          postLoadGuard{ isSeamlessShip ? cfg.postLoadUpdateMs : -1.0f };
            const ArrivalWaits::Scope     arrivalWaits{ isSeamlessShip };
            const CompanionArrival::Scope companions{ walksThroughBay };
            g_walksThrough = walksThroughBay;
            result = origFn(player);
            g_walksThrough = false;
        }

        m_shipExteriorExitInFlight.store(false, std::memory_order_release);
        m_seamlessShipInFlight.store(false, std::memory_order_release);
        m_positionPlayerInFlight.store(false, std::memory_order_release);

        const double endMs = Engine::NowMs();
        const double totalMs = endMs - startMs;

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
                bool wentThrough = false;
                {
                    std::scoped_lock lock{ m_stateMutex };
                    wentThrough = m_activeCommit.openedDoorB;
                }
                if (m_forceLoadBypassed) {
                    Engine::RunMinimalExteriorFinalizer();
                } else {
                    Engine::SnapFadeNodes();
                }
                // Someone who walks through sees the same things before and after, so the lighting has to carry on.
                if (wentThrough) {
                    LightingBlend::Start();
                } else {
                    Engine::RestartExposure();
                }
                VisualSnap::GetSingleton().ArmOnArrival(m_forceLoadBypassed ? "landed ship exit" : "ship interior arrival", !wentThrough);
            }

            (void)Engine::ClearPlayerPendingTravelAutosaveBit(player);

            // Clear orphaned DoorAnimInProgress on departing door
            if (m_swappedDoorFormId != 0u) {
                if (auto* depDoor = RE::TESForm::LookupByID<RE::TESObjectREFR>(m_swappedDoorFormId); depDoor) {
                    (void)Engine::ClearDoorAnimInProgress(depDoor);
                }
            }

            // Defer bSaveOnTravel autosave until an open bay doorway has closed
            bool wasFlushingAutosave = false;
            {
                std::scoped_lock lock{ m_stateMutex };
                wasFlushingAutosave = m_deferredAutosave.flushingNow;
            }
            if (cfg.deferTravelAutosaveAtDoorway && (!hadAutosaveBefore || wasFlushingAutosave) &&
                Engine::IsSaveLoadManagerAutosavePending()) {
                if (Engine::ClearSaveLoadManagerPendingAutosave()) {
                    std::scoped_lock lock{ m_stateMutex };
                    m_deferredAutosave.pending = true;
                    m_deferredAutosave.flushingNow = false;
                    m_deferredAutosave.armedAtMs = endMs;
                    m_deferredAutosave.doorwayClearSinceMs = 0.0;
                }
            }

            ActiveCommitContext doneCommit{};
            {
                std::scoped_lock lock{ m_stateMutex };
                doneCommit = m_activeCommit;
                m_activeCommit = ActiveCommitContext{};
            }
            if (doneCommit.active && player) {
                const auto  arrived = player->GetPosition();
                const float pushedMeters = std::hypot(arrived.x - doneCommit.target.x, arrived.y - doneCommit.target.y);
                const Vec3  target =
                    doneCommit.openedDoorB ? doneCommit.target : MoveClearOfShutDoor(doneCommit.frame, doneCommit.target);
                // The game's floor check can still leave the player a little above the target, and in front of a door that
                // stayed shut the target is another one.
                (void)Engine::SetPlayerPositionSafe(player, RE::NiPoint3{ target.x, target.y, target.z });
                if (const auto* const locomotion = GetLocomotion(); locomotion && doneCommit.openedDoorB) {
                    // A ship's interior has coordinates of its own, so to OSF Locomotion this looks like a teleport. It
                    // would stop the player, who then takes half a second to get back up to speed.
                    locomotion->NotifyTeleportCarry(doneCommit.walkingVelocity.x, doneCommit.walkingVelocity.y, 1u, kKeepSpeedMs);
                }
                REX::INFO("[Ship] Bay CROSSED dir={} atSeam={} target=({:.2f},{:.2f},{:.2f}) heading={:.2f} pushedMeters={:.2f} offTargetMeters={:.2f} walkingMps={:.2f}",
                    doneCommit.isBoard ? "BoardDoor" : "ExitDoor", doneCommit.frame.atSeam, target.x, target.y, target.z,
                    player->GetAngle().z, pushedMeters,
                    Dist3D(player->GetPosition(), RE::NiPoint3{ target.x, target.y, target.z }),
                    std::hypot(doneCommit.walkingVelocity.x, doneCommit.walkingVelocity.y));
            }

            // Arm arrival Door B watch for horizontal landing bay walk-throughs
            if (doneCommit.active && doneCommit.openedDoorB && doneCommit.doorBFormId != 0u &&
                player && player->parentCell) {
                const Vec3  doorBPos = doneCommit.frame.doorBPos;
                const float arrDist = Dist3D(player->GetPosition(), RE::NiPoint3{ doorBPos.x, doorBPos.y, doorBPos.z });
                std::scoped_lock lock{ m_stateMutex };
                m_arrivalDoor = ArrivalDoorWatch{};
                m_arrivalDoor.active = true;
                m_arrivalDoor.isExterior = doneCommit.isExit;
                m_arrivalDoor.detachShipSubSceneOnClose = doneCommit.isExit && doneCommit.shipReturnRetained;
                m_arrivalDoor.returnWalkArmed = false;
                m_arrivalDoor.doorFormId = doneCommit.doorBFormId;
                m_arrivalDoor.partnerDoorFormId = doneCommit.doorAFormId;
                m_arrivalDoor.hiddenPartnerDoorFormId = doneCommit.hiddenPartnerDoorAId;
                m_arrivalDoor.cellFormId = player->parentCell->GetFormID();
                m_arrivalDoor.worldSpaceFormId =
                    (!player->parentCell->IsInterior() && player->parentCell->cellWorldspace)
                        ? player->parentCell->cellWorldspace->GetFormID()
                        : 0u;
                m_arrivalDoor.partnerWorldSpaceFormId = doneCommit.sourceWorldSpaceFormId;
                m_arrivalDoor.shipHandle = doneCommit.shipHandle;
                m_arrivalDoor.shipFormId = doneCommit.shipFormId;
                m_arrivalDoor.doorPos = doorBPos;
                m_arrivalDoor.flippedFrame = FlipDoorwayFrame(doneCommit.frame);
                m_arrivalDoor.effectiveCloseDistMeters =
                    (std::max)(cfg.walkThrough.arrivalDoorCloseDistMeters, arrDist + 0.90f);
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

    void ShipTransitionController::Hook_MovePlayerToInteriorCell(
        RE::PlayerCharacter* player,
        RE::NiPoint3*        pos,
        RE::NiPoint3*        rot,
        RE::TESObjectCELL*   cell,
        bool                 a5,
        bool                 a6,
        bool                 a7,
        bool                 a8,
        std::uint32_t        a9)
    {
        auto&        ctrl = GetSingleton();
        const double t0 = Engine::NowMs();
        ArrivalWaits::ArriveInside(cell);
        s_origMoveInterior(player, pos, rot, cell, a5, a6, a7, a8, a9);
        ctrl.m_moveIntMsInPos += (Engine::NowMs() - t0);

        if (!ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) || !cell) {
            return;
        }

        std::uint32_t doorAId = 0u;
        std::uint32_t doorBId = 0u;
        bool          isBoardWt = false;
        {
            std::scoped_lock lock{ ctrl.m_stateMutex };
            if (ctrl.m_activeCommit.active && ctrl.m_activeCommit.isBoard &&
                ctrl.m_activeCommit.destCellFormId == cell->GetFormID()) {
                isBoardWt = true;
                doorAId = ctrl.m_activeCommit.doorAFormId;
                doorBId = ctrl.m_activeCommit.doorBFormId;
            }
        }

        if (isBoardWt && doorBId != 0u) {
            bool          openedB = false;
            std::uint32_t culledDoorA = 0u;
            if (auto* doorB = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorBId);
                doorB && !doorB->IsDisabled() && !doorB->IsDeleted()) {
                RestoreHiddenRefById(doorBId, "ship board arrival Door B");
                openedB = ctrl.OpenArrivalDoor(doorB);
            }
            if (doorAId != 0u) {
                if (auto* doorA = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorAId);
                    doorA && !doorA->IsDisabled() && !doorA->IsDeleted()) {
                    SnapCloseDoorRef(doorA, true, false);
                    if (openedB && TryHideRefById(doorAId)) {
                        culledDoorA = doorAId;
                    }
                }
            }
            if (openedB) {
                ctrl.SetStroudBayHullHidden(true);
            } else {
                ctrl.RestoreStroudBayHull("ship board arrival Door B stayed shut");
            }
            std::scoped_lock lock{ ctrl.m_stateMutex };
            ctrl.m_activeCommit.openedDoorB = openedB;
            ctrl.m_activeCommit.hiddenDoorBFormId = 0u;
            ctrl.m_activeCommit.hiddenPartnerDoorAId = culledDoorA;
        }
    }

    void ShipTransitionController::Hook_MovePlayerToExteriorWorldSpace(
        RE::PlayerCharacter* player,
        RE::NiPoint3*        pos,
        RE::NiPoint3*        rot,
        RE::TESWorldSpace*   ws,
        bool                 a5,
        bool                 a6,
        bool                 a7,
        bool                 a8)
    {
        auto&        ctrl = GetSingleton();
        const double t0 = Engine::NowMs();
        if (pos) {
            ArrivalWaits::ArriveOutside(ws, *pos);
        }
        s_origMoveExterior(player, pos, rot, ws, a5, a6, a7, a8);
        ctrl.m_moveExtMsInPos += (Engine::NowMs() - t0);

        if (!ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) || !ws) {
            return;
        }

        std::uint32_t doorAId = 0u;
        std::uint32_t doorBId = 0u;
        bool          isExitWt = false;
        {
            std::scoped_lock lock{ ctrl.m_stateMutex };
            if (ctrl.m_activeCommit.active && ctrl.m_activeCommit.isExit) {
                isExitWt = true;
                doorAId = ctrl.m_activeCommit.doorAFormId;
                doorBId = ctrl.m_activeCommit.doorBFormId;
            }
        }

        if (isExitWt && doorBId != 0u) {
            std::uint32_t retainedShipId = 0u;
            std::uint32_t retainedCellId = 0u;
            const bool    shipReturnRetained =
                ShipSubSceneManager::GetSingleton().ConsumeExitReturnBayRetained(retainedShipId, retainedCellId);

            bool          openedB = false;
            std::uint32_t culledDoorA = 0u;
            if (auto* doorB = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorBId);
                doorB && !doorB->IsDisabled() && !doorB->IsDeleted()) {
                RestoreHiddenRefById(doorBId, "ship exit arrival");
                openedB = shipReturnRetained && ctrl.OpenArrivalDoor(doorB);
            }
            if (openedB) {
                // Seen from outside the Stroud hull shell looks right again, but the way back in still leads through it.
                ctrl.SetStroudBayHullHidden(false);
            } else {
                ctrl.RestoreStroudBayHull("ship exit arrival");
            }
            if (doorAId != 0u) {
                if (auto* doorA = RE::TESForm::LookupByID<RE::TESObjectREFR>(doorAId);
                    doorA && !doorA->IsDisabled() && !doorA->IsDeleted()) {
                    SnapCloseDoorRef(doorA, true, false);
                    if (openedB && TryHideRefById(doorAId)) {
                        culledDoorA = doorAId;
                    }
                }
            }
            if (shipReturnRetained && !openedB) {
                (void)ShipSubSceneManager::GetSingleton().DetachManagedSubSceneIfNeeded("ship exit Door B open failed");
            }

            std::scoped_lock lock{ ctrl.m_stateMutex };
            ctrl.m_activeCommit.openedDoorB = openedB;
            ctrl.m_activeCommit.hiddenDoorBFormId = 0u;
            ctrl.m_activeCommit.shipReturnRetained = shipReturnRetained && openedB;
            ctrl.m_activeCommit.hiddenPartnerDoorAId = culledDoorA;
        }
    }

    void ShipTransitionController::Hook_EndLoadingScreen(bool a1, void* a2, bool a3, float a4, bool a5)
    {
        auto& ctrl = GetSingleton();
        if (ctrl.m_positionPlayerInFlight.load(std::memory_order_acquire)) {
            ctrl.m_endLoadingScreenRan = true;
        }
        s_origEndLoadingScreen(a1, a2, a3, a4, a5);
    }

    // Whenever the player is moved to another cell, the game gets ready for a loading screen: it throws away the main
    // reflections and takes new ones, and until they are ready pictures can turn white. The loading screen hides that, and
    // closing it ends these preparations. Without one the reflections change over little by little, as they do on foot.
    RE::BSEventNotifyControl ShipTransitionController::Hook_LoadScreenPlayerMoved(void* handler, const void* event, void* source)
    {
        if (GetSingleton().m_seamlessShipInFlight.load(std::memory_order_acquire) && Engine::ReadGlobalLoadingScreenActive() == 0u) {
            return RE::BSEventNotifyControl::kContinue;
        }
        return s_origLoadScreenPlayerMoved(handler, event, source);
    }

    void ShipTransitionController::Hook_MoveIntSwitchCell(
        void*              tes,
        RE::TESObjectCELL* cell,
        RE::NiPoint3*      pos,
        bool               flag)
    {
        auto& ctrl = GetSingleton();

        // ScopedSyncShipPackInGuard: temporarily raise g_bLoadingScreenActive=1 across SwitchInteriorCell
        // for seamless SpaceshipInterior boarding so native synchronous PackIn hydration completes before
        // PositionPlayer seats the player in the pilot chair ([R] Cockpit) or renders hab interiors.
        struct ScopedSyncShipPackInGuard
        {
            ShipTransitionController& ctrlRef;
            bool                      active{ false };

            ScopedSyncShipPackInGuard(ShipTransitionController& c, bool enable) noexcept
                : ctrlRef(c)
                , active(enable && Engine::ReadGlobalLoadingScreenActive() == 0u)
            {
                if (active) {
                    ctrlRef.m_syncShipPackInActive.store(true, std::memory_order_release);
                    Engine::WriteGlobalLoadingScreenActive(1u);
                }
            }

            ~ScopedSyncShipPackInGuard() noexcept
            {
                if (active) {
                    Engine::WriteGlobalLoadingScreenActive(0u);
                    ctrlRef.m_syncShipPackInActive.store(false, std::memory_order_release);
                }
            }
        };

        const bool syncShipPackIn =
            ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) &&
            cell != nullptr &&
            Engine::ClassifyInteriorCell(cell) == InteriorCellKind::kSpaceshipInterior;

        ScopedSyncShipPackInGuard syncGuard{ ctrl, syncShipPackIn };
        s_origMoveIntSwitchCell(tes, cell, pos, flag);
    }

    void ShipTransitionController::HandleMoveIntFloorSnapSetPos(
        void (*origFn)(RE::Actor*, RE::NiPoint3*, bool),
        RE::Actor*    actor,
        RE::NiPoint3* pos,
        bool          flag)
    {
        auto& ctrl = GetSingleton();
        if (ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire) &&
            pos != nullptr && actor == RE::PlayerCharacter::GetSingleton()) {
            bool  activeWt = false;
            float targetZ = 0.0f;
            {
                std::scoped_lock lock{ ctrl.m_stateMutex };
                activeWt = ctrl.m_activeCommit.active;
                targetZ = ctrl.m_activeCommit.target.z;
            }
            if (activeWt) {
                const float dz = pos->z - targetZ;
                if (dz > 0.005f && dz <= 0.55f) {
                    pos->z = targetZ;
                    return;
                }
            }
        }
        origFn(actor, pos, flag);
    }

    void ShipTransitionController::Hook_MoveIntFloorSnapSetPos(
        RE::Actor*    actor,
        RE::NiPoint3* pos,
        bool          flag)
    {
        HandleMoveIntFloorSnapSetPos(s_origMoveIntFloorSnapSetPos, actor, pos, flag);
    }

    void ShipTransitionController::Hook_MoveIntFloorSnapSetPos2(
        RE::Actor*    actor,
        RE::NiPoint3* pos,
        bool          flag)
    {
        HandleMoveIntFloorSnapSetPos(s_origMoveIntFloorSnapSetPos2, actor, pos, flag);
    }

    void ShipTransitionController::Hook_MoveIntUpdateCamera(RE::PlayerCharacter* player)
    {
        auto& ctrl = GetSingleton();
        if (ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire)) {
            ActiveCommitContext snapCopy{};
            {
                std::scoped_lock lock{ ctrl.m_stateMutex };
                snapCopy = ctrl.m_activeCommit;
            }
            const bool useContinuous = snapCopy.active && snapCopy.camSnap.valid;
            if (Engine::SyncThirdPersonCameraForSeamlessArrival(
                    player,
                    useContinuous ? &snapCopy.camSnap : nullptr,
                    useContinuous ? snapCopy.frame.deltaYawRad : 0.0f,
                    useContinuous ? &snapCopy.frame : nullptr) &&
                useContinuous) {
                std::scoped_lock lock{ ctrl.m_stateMutex };
                ctrl.m_activeCommit.camSynced = true;
            }
        }
        s_origMoveIntUpdateCamera(player);
    }

    void ShipTransitionController::Hook_MoveIntResetCamRigidBody(std::uintptr_t cam)
    {
        auto& ctrl = GetSingleton();
        if (ctrl.m_seamlessShipInFlight.load(std::memory_order_acquire)) {
            ActiveCommitContext snapCopy{};
            {
                std::scoped_lock lock{ ctrl.m_stateMutex };
                snapCopy = ctrl.m_activeCommit;
            }
            if (snapCopy.active && snapCopy.camSynced) {
                (void)Engine::RestoreThirdPersonCameraYawAfterMoveInt(
                    snapCopy.camSnap, snapCopy.frame.deltaYawRad);
                return;
            }
        }
        s_origMoveIntResetCamRigidBody(cam);
    }

    bool ShipTransitionController::Hook_SaveInternal(
        void*         mgr,
        void*         saveFile,
        std::uint32_t a3,
        std::uint32_t a4)
    {
        auto& ctrl = GetSingleton();
        ctrl.StepOutOfOpenBay();
        ctrl.SnapCloseAllOpenBayDoorsForSave("SaveGuard");
        CompanionArrival::BringInNow();
        VisualSnap::GetSingleton().RestoreNow("SaveGuard");
        ShipSubSceneManager::GetSingleton().OnPreSave(Engine::NowMs(), "SaveGuard");
        return s_origSaveInternal(mgr, saveFile, a3, a4);
    }

    void ShipTransitionController::Hook_EvictDestroyCell(void* tes, RE::TESObjectCELL* cell, void* a3)
    {
        if (cell) {
            const std::uint32_t cellId = cell->GetFormID();
            ShipSubSceneManager::GetSingleton().OnCellEvict(cellId, "LoadedCellDB_Evict");
        }
        s_origEvictDestroyCell(tes, cell, a3);
    }

    void ShipTransitionController::Hook_CacheEvictUnload3D(RE::TESObjectCELL* cell)
    {
        if (cell) {
            const std::uint32_t cellId = cell->GetFormID();
            ShipSubSceneManager::GetSingleton().OnCellEvict(cellId, "CacheEvictUnload3D");
        }
        s_origCacheEvictUnload3D(cell);
    }

    void ShipTransitionController::HandleRefMoveTo(
        RefMoveToFn        origFn,
        RE::TESObjectREFR* self,
        RE::TESObjectREFR* target,
        float              offX,
        float              offY,
        float              offZ)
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
        origFn(self, target, offX, offY, offZ);
    }

    void ShipTransitionController::Hook_RefMoveTo1(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ)
    {
        HandleRefMoveTo(s_origRefMoveTo1, self, target, offX, offY, offZ);
    }

    void ShipTransitionController::Hook_RefMoveTo2(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ)
    {
        HandleRefMoveTo(s_origRefMoveTo2, self, target, offX, offY, offZ);
    }

    void ShipTransitionController::Hook_RefMoveToConsole(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ)
    {
        HandleRefMoveTo(s_origRefMoveToConsole, self, target, offX, offY, offZ);
    }

    void ShipTransitionController::Hook_RefMoveToTask1(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ)
    {
        HandleRefMoveTo(s_origRefMoveToTask1, self, target, offX, offY, offZ);
    }

    void ShipTransitionController::Hook_RefMoveToTask2(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ)
    {
        HandleRefMoveTo(s_origRefMoveToTask2, self, target, offX, offY, offZ);
    }
}
