#pragma once

#include "DoorwayMath.h"
#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <atomic>
#include <cstdint>
#include <mutex>

namespace OSF::Seamless
{
    class ShipTransitionController final :
        public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
        public RE::BSTEventSink<RE::TESLoadGameEvent>
    {
    public:
        static ShipTransitionController& GetSingleton();

        // False when a hook is missing. The mod does nothing then.
        [[nodiscard]] bool OnPluginLoad();
        void OnDataLoaded();
        void OnFrame();
        void ResetRuntimeState(const char* reason);

        [[nodiscard]] bool                 IsPositionPlayerInFlight() const noexcept { return m_positionPlayerInFlight.load(std::memory_order_acquire); }

        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::TESLoadGameEvent& event, RE::BSTEventSource<RE::TESLoadGameEvent>*) override;

    private:
        ShipTransitionController() = default;
        ~ShipTransitionController() override = default;

        struct Hooks;
        [[nodiscard]] static bool AreHooksInstalled();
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
        bool HandlePositionPlayer(RE::PlayerCharacter* player, const REL::THook<bool(RE::PlayerCharacter*)>& original);
        // What the game does once a door has opened for the player, but without its loading screen where that is possible.
        // walkThroughCommit: they have walked through a bay that was held open, so it must not be held open again. The game
        // did not call then, so a mod that hooked the door after this one is left out.
        void GoThroughDoor(void* self, RE::TESObjectREFR* doorRef, RE::PlayerCharacter* player, bool walkThroughCommit);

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
    };
}
