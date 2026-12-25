#pragma once

#include "DoorwayMath.h"
#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <atomic>
#include <cstdint>
#include <mutex>

namespace OSF::Seamless
{
    struct ControllerHookStatus
    {
        bool runtimeVersionOk{ false };
        bool doorHandleOpenHooked{ false };
        bool doorActivateHooked{ false };
        bool animGraphRedirectHooked{ false };
        bool swapRequestHooked{ false };
        bool mainUpdateWaitPumpHooked{ false };
        bool mainUpdateStartLoadingHooked{ false };
        bool positionPlayerCaller1Hooked{ false };
        bool positionPlayerCaller2Hooked{ false };
        bool posPlayerForceLoadHooked{ false };
        bool moveInteriorHooked{ false };
        bool moveExteriorHooked{ false };
        bool endLoadingHooked{ false };
        bool loadScreenPlayerMovedHooked{ false };
        bool moveIntSwitchCellHooked{ false };
        bool moveIntFloorSnapHooked{ false };
        bool moveIntFloorSnap2Hooked{ false };
        bool moveIntUpdateCameraHooked{ false };
        bool moveIntResetCamRigidBodyHooked{ false };
        bool saveInternalHooked{ false };
        bool evictDestroyCellHooked{ false };
        bool cacheEvictUnload3DHooked{ false };
        bool refMoveToGuardHooked{ false };

        bool renderPumpVerified{ false };
        bool doorHelpersVerified{ false };
        bool doorLockHelperVerified{ false };
        bool doorAudioHelpersVerified{ false };
        bool visualHideHelpersVerified{ false };
        bool havokHelpersVerified{ false };
        bool movementHelpersVerified{ false };

        [[nodiscard]] bool CoreHooksHealthy() const noexcept
        {
            return runtimeVersionOk &&
                   doorHandleOpenHooked &&
                   swapRequestHooked &&
                   mainUpdateWaitPumpHooked &&
                   mainUpdateStartLoadingHooked &&
                   positionPlayerCaller1Hooked &&
                   positionPlayerCaller2Hooked &&
                   moveInteriorHooked &&
                   moveExteriorHooked &&
                   moveIntSwitchCellHooked &&
                   renderPumpVerified &&
                   doorHelpersVerified;
        }
    };

    class ShipTransitionController final :
        public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
        public RE::BSTEventSink<RE::TESLoadGameEvent>
    {
    public:
        static ShipTransitionController& GetSingleton();

        void OnPluginLoad(REL::Version runtimeVersion);
        void OnDataLoaded();
        void OnFrame();
        void ResetRuntimeState(const char* reason);

        [[nodiscard]] ControllerHookStatus GetHookStatus() const noexcept { return m_hooks; }
        [[nodiscard]] bool                 IsPositionPlayerInFlight() const noexcept { return m_positionPlayerInFlight.load(std::memory_order_acquire); }

        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::TESLoadGameEvent& event, RE::BSTEventSource<RE::TESLoadGameEvent>*) override;

    private:
        ShipTransitionController() = default;
        ~ShipTransitionController() override = default;

        void InstallHooks();
        void RegisterEventSinks();

        // Horizontal bay walk-through & arrival Door B servicing (game thread only)
        bool TryEnterBayWalkThroughHold(
            RE::TESObjectREFR*     doorRef,
            const Engine::DoorInfo& info,
            RE::PlayerCharacter*   player,
            double                 nowMs);
        void ServiceWalkThrough(double nowMs);
        void ServiceArrivalDoor(double nowMs);
        // The door opens at once, but the next picture would still show it shut, or half open, right in front of the player.
        // So its parts stay hidden until its animation has caught up.
        [[nodiscard]] bool OpenArrivalDoor(RE::TESObjectREFR* door);
        void               ShowArrivalDoorOnceOpen();
        void ServiceDeferredTravelAutosave(double nowMs);
        [[nodiscard]] bool IsInMenuOrLoading() const;
        // Closing a door on the player shoves them through it and under the floor, and the save would keep them there.
        void StepOutOfOpenBay();
        void SnapCloseAllOpenBayDoorsForSave(const char* reason);

        // Stroud-Eklund Stability Pro bays have a solid outer hull shell across the doorway. It has to be passable while
        // the bay is open, and hidden as well while the player sees its back from inside.
        void OpenStroudBayHullNearDoor(
            RE::TESWorldSpace* ws, const Vec3& extDoorPos, bool viewedFromInside, const char* reason);
        void SetStroudBayHullHidden(bool hidden);
        void RestoreStroudBayHull(const char* reason);

        // Core transition commit orchestrator
        bool HandlePositionPlayer(
            RE::PlayerCharacter* player,
            bool (*origFn)(RE::PlayerCharacter*),
            const char* callerTag);

        // Hook thunks
        static bool Hook_DoorActivate(void* doorBase, Engine::DoorActivateParamsView* params);
        static void Hook_DoorHandleOpen(void* self, RE::TESObjectREFR* doorRef, RE::TESObjectREFR* activator);
        static bool Hook_AnimGraphInstantiate(void* comp, void* holder, void* outGraphPtr, void* outGraphPath, void* cachedHandles);
        static void Hook_SwapTeleportRequest(void* playerSlot, Engine::TeleportRequestView* localReq);
        static void Hook_MainWaitPumpMessages();
        static void Hook_MainUpdateStartLoadingScreen(void* a1, bool a2, std::uint32_t a3, bool a4, bool a5);
        static bool Hook_PositionPlayerCaller1(RE::PlayerCharacter* player);
        static bool Hook_PositionPlayerCaller2(RE::PlayerCharacter* player);
        static void Hook_PosPlayerForceLoadExt(Engine::ForceLoadingScreenCtx* ctx);
        static void Hook_MovePlayerToInteriorCell(
            RE::PlayerCharacter* player,
            RE::NiPoint3*        pos,
            RE::NiPoint3*        rot,
            RE::TESObjectCELL*   cell,
            bool                 a5,
            bool                 a6,
            bool                 a7,
            bool                 a8,
            std::uint32_t        a9);
        static void Hook_MovePlayerToExteriorWorldSpace(
            RE::PlayerCharacter* player,
            RE::NiPoint3*        pos,
            RE::NiPoint3*        rot,
            RE::TESWorldSpace*   ws,
            bool                 a5,
            bool                 a6,
            bool                 a7,
            bool                 a8);
        static void Hook_EndLoadingScreen(bool a1, void* a2, bool a3, float a4, bool a5);
        static RE::BSEventNotifyControl Hook_LoadScreenPlayerMoved(void* handler, const void* event, void* source);
        static void Hook_MoveIntSwitchCell(void* tes, RE::TESObjectCELL* cell, RE::NiPoint3* pos, bool flag);
        static void HandleMoveIntFloorSnapSetPos(void (*origFn)(RE::Actor*, RE::NiPoint3*, bool), RE::Actor* actor, RE::NiPoint3* pos, bool flag);
        static void Hook_MoveIntFloorSnapSetPos(RE::Actor* actor, RE::NiPoint3* pos, bool flag);
        static void Hook_MoveIntFloorSnapSetPos2(RE::Actor* actor, RE::NiPoint3* pos, bool flag);
        static void Hook_MoveIntUpdateCamera(RE::PlayerCharacter* player);
        static void Hook_MoveIntResetCamRigidBody(std::uintptr_t cam);
        static bool Hook_SaveInternal(void* mgr, void* saveFile, std::uint32_t a3, std::uint32_t a4);
        static void Hook_EvictDestroyCell(void* tes, RE::TESObjectCELL* cell, void* a3);
        static void Hook_CacheEvictUnload3D(RE::TESObjectCELL* cell);

        using RefMoveToFn = void (*)(RE::TESObjectREFR*, RE::TESObjectREFR*, float, float, float);
        static void HandleRefMoveTo(RefMoveToFn origFn, RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ);
        static void Hook_RefMoveTo1(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ);
        static void Hook_RefMoveTo2(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ);
        static void Hook_RefMoveToConsole(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ);
        static void Hook_RefMoveToTask1(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ);
        static void Hook_RefMoveToTask2(RE::TESObjectREFR* self, RE::TESObjectREFR* target, float offX, float offY, float offZ);

        struct WalkThroughSession
        {
            bool               active{ false };
            void*              openCloseSelf{ nullptr };
            RE::TESObjectREFR* doorRef{ nullptr };
            std::uint32_t      doorFormId{ 0 };
            std::uint32_t      linkedDoorFormId{ 0 };
            std::uint32_t      hiddenDoorBFormId{ 0 };
            std::uint32_t      sourceCellFormId{ 0 };
            std::uint32_t      sourceWorldSpaceFormId{ 0 };
            std::uint32_t      destCellFormId{ 0 };
            std::uint32_t      destWorldSpaceFormId{ 0 };
            std::uint32_t      shipHandle{ 0 };
            std::uint32_t      shipFormId{ 0 };
            bool               isBoard{ false };
            bool               isExit{ false };
            DoorwayFrame       frame{};
            double             lastTickMs{ 0.0 };
            double             elapsedActiveMs{ 0.0 };
        };

        struct PendingArrivalOverride
        {
            bool                              active{ false };
            bool                              isBoard{ false };
            bool                              isExit{ false };
            std::uint32_t                     sourceDoorFormId{ 0 };
            std::uint32_t                     linkedDoorFormId{ 0 };
            std::uint32_t                     hiddenDoorBFormId{ 0 };
            std::uint32_t                     sourceWorldSpaceFormId{ 0 };
            std::uint32_t                     destCellFormId{ 0 };
            std::uint32_t                     shipHandle{ 0 };
            std::uint32_t                     shipFormId{ 0 };
            Vec3                              position{};
            Vec3                              rotation{};
            Vec3                              walkingVelocity{};  // as seen from the far side
            DoorwayFrame                      frame{};
            Engine::ThirdPersonCameraSnapshot camSnap{};
        };

        struct ActiveCommitContext
        {
            bool                              active{ false };
            bool                              isBoard{ false };
            bool                              isExit{ false };
            bool                              camSynced{ false };
            std::uint32_t                     doorAFormId{ 0 };
            std::uint32_t                     doorBFormId{ 0 };
            std::uint32_t                     hiddenDoorBFormId{ 0 };
            std::uint32_t                     sourceWorldSpaceFormId{ 0 };
            std::uint32_t                     destCellFormId{ 0 };
            std::uint32_t                     shipHandle{ 0 };
            std::uint32_t                     shipFormId{ 0 };
            std::uint32_t                     hiddenPartnerDoorAId{ 0 };
            bool                              openedDoorB{ false };
            bool                              shipReturnRetained{ false };
            Vec3                              target{};
            Vec3                              walkingVelocity{};
            DoorwayFrame                      frame{};
            Engine::ThirdPersonCameraSnapshot camSnap{};
        };

        struct ArrivalDoorWatch
        {
            bool          active{ false };
            bool          isExterior{ false };
            bool          detachShipSubSceneOnClose{ false };
            bool          returnWalkArmed{ false };
            std::uint32_t doorFormId{ 0 };
            std::uint32_t partnerDoorFormId{ 0 };
            std::uint32_t hiddenPartnerDoorFormId{ 0 };
            std::uint32_t cellFormId{ 0 };
            std::uint32_t worldSpaceFormId{ 0 };
            std::uint32_t partnerWorldSpaceFormId{ 0 };
            std::uint32_t shipHandle{ 0 };
            std::uint32_t shipFormId{ 0 };
            Vec3          doorPos{};
            DoorwayFrame  flippedFrame{};
            float         effectiveCloseDistMeters{ 4.5f };
            double        lastTickMs{ 0.0 };
            double        elapsedActiveMs{ 0.0 };
        };

        struct HiddenDoorParts
        {
            std::uint32_t doorFormId{ 0 };
            std::uint64_t parts{ 0 };
            int           framesLeft{ 0 };
        };

        struct DeferredTravelAutosaveState
        {
            bool   pending{ false };
            bool   flushingNow{ false };
            double armedAtMs{ 0.0 };
            double doorwayClearSinceMs{ 0.0 };
        };

        ControllerHookStatus m_hooks{};
        bool                 m_eventSinksRegistered{ false };

        mutable std::mutex          m_stateMutex;
        WalkThroughSession          m_walkThrough{};
        PendingArrivalOverride      m_pendingArrival{};
        ActiveCommitContext         m_activeCommit{};
        ArrivalDoorWatch            m_arrivalDoor{};
        HiddenDoorParts             m_hiddenDoorParts{};
        DeferredTravelAutosaveState m_deferredAutosave{};
        std::uint32_t               m_suppressedStaleHandleOpenDoorId{ 0 };
        double                      m_suppressedStaleHandleOpenUntilMs{ 0.0 };

        // Scoped HandleOpen -> SwapTeleportRequest flags (game thread only)
        bool          m_inScopedNoFadeActivation{ false };
        bool          m_scopedPreserveAutosave{ true };
        std::uint32_t m_swappedDoorFormId{ 0 };
        bool          m_swappedSkipLoading{ false };
        bool          m_committingFromWalkThrough{ false };

        // In-flight PositionPlayer flags (read from render pump & inner hooks)
        std::atomic<bool>          m_positionPlayerInFlight{ false };
        std::atomic<bool>          m_seamlessShipInFlight{ false };
        std::atomic<bool>          m_shipExteriorExitInFlight{ false };
        std::atomic<bool>          m_syncShipPackInActive{ false };
        bool                       m_forceLoadBypassed{ false };
        bool                       m_raisedSkipInForceLoad{ false };
        bool                       m_endLoadingScreenRan{ false };
        bool                       m_loadMenuOpenedInPos{ false };
        bool                       m_faderMenuOpenedInPos{ false };
        double                     m_moveIntMsInPos{ 0.0 };
        double                     m_moveExtMsInPos{ 0.0 };
        double                     m_lastRenderPumpMs{ 0.0 };

        std::atomic<std::uint32_t> m_openStroudBayHullFormId{ 0 };

        // Original hook trampolines
        static inline bool (*s_origDoorActivate)(void*, Engine::DoorActivateParamsView*){ nullptr };
        static inline void (*s_origHandleOpen)(void*, RE::TESObjectREFR*, RE::TESObjectREFR*){ nullptr };
        static inline bool (*s_origAnimGraphInstantiate)(void*, void*, void*, void*, void*){ nullptr };
        static inline void (*s_origSwapTeleportRequest)(void*, Engine::TeleportRequestView*){ nullptr };
        static inline void (*s_origMainWaitPumpMessages)(){ nullptr };
        static inline void (*s_origMainUpdateStartLoading)(void*, bool, std::uint32_t, bool, bool){ nullptr };
        static inline bool (*s_origPositionPlayer1)(RE::PlayerCharacter*){ nullptr };
        static inline bool (*s_origPositionPlayer2)(RE::PlayerCharacter*){ nullptr };
        static inline void (*s_origPosPlayerForceLoadExt)(Engine::ForceLoadingScreenCtx*){ nullptr };
        static inline void (*s_origMoveInterior)(RE::PlayerCharacter*, RE::NiPoint3*, RE::NiPoint3*, RE::TESObjectCELL*, bool, bool, bool, bool, std::uint32_t){ nullptr };
        static inline void (*s_origMoveExterior)(RE::PlayerCharacter*, RE::NiPoint3*, RE::NiPoint3*, RE::TESWorldSpace*, bool, bool, bool, bool){ nullptr };
        static inline void (*s_origEndLoadingScreen)(bool, void*, bool, float, bool){ nullptr };
        static inline RE::BSEventNotifyControl (*s_origLoadScreenPlayerMoved)(void*, const void*, void*){ nullptr };
        static inline void (*s_origMoveIntSwitchCell)(void*, RE::TESObjectCELL*, RE::NiPoint3*, bool){ nullptr };
        static inline void (*s_origMoveIntFloorSnapSetPos)(RE::Actor*, RE::NiPoint3*, bool){ nullptr };
        static inline void (*s_origMoveIntFloorSnapSetPos2)(RE::Actor*, RE::NiPoint3*, bool){ nullptr };
        static inline void (*s_origMoveIntUpdateCamera)(RE::PlayerCharacter*){ nullptr };
        static inline void (*s_origMoveIntResetCamRigidBody)(std::uintptr_t){ nullptr };
        static inline bool (*s_origSaveInternal)(void*, void*, std::uint32_t, std::uint32_t){ nullptr };
        static inline void (*s_origEvictDestroyCell)(void*, RE::TESObjectCELL*, void*){ nullptr };
        static inline void (*s_origCacheEvictUnload3D)(RE::TESObjectCELL*){ nullptr };
        static inline RefMoveToFn s_origRefMoveTo1{ nullptr };
        static inline RefMoveToFn s_origRefMoveTo2{ nullptr };
        static inline RefMoveToFn s_origRefMoveToConsole{ nullptr };
        static inline RefMoveToFn s_origRefMoveToTask1{ nullptr };
        static inline RefMoveToFn s_origRefMoveToTask2{ nullptr };
    };
}
