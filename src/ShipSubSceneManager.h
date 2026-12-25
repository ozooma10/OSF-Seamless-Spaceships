#pragma once

#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <atomic>
#include <cstdint>
#include <mutex>

namespace OSF::Seamless
{
    struct ShipHookStatus
    {
        bool helpersVerified{ false };
        bool subSceneHelpersVerified{ false };
        bool cockpitBoardHooked{ false };
        bool cockpitExitHooked{ false };
        bool dockedCockpitBoardHooked{ false };
        bool switchExtDetachHooked{ false };
    };

    class ShipSubSceneManager
    {
    public:
        enum class ArmedKind : std::uint8_t
        {
            kNone = 0,
            kLandedDoorBoard,
            kLandedDoorExit,
            kLandedCockpitBoard,
            kLandedCockpitExit,
            kDockedDoorBoard,
            kDockedDoorReturn,
            kDockedCockpitBoard,
            kDockedCockpitReturn
        };

        enum class ManagedSubSceneMode : std::uint8_t
        {
            kNone = 0,
            kPreMountedForBoard,
            kRetainedForReturnBay,
            kApproachLandedVerticalBay,
            kApproachLandedHorizontalBay,
            kApproachDockedBoardPartner,
            kApproachDockedReturnHome
        };

        struct ShipDoorEvaluation
        {
            bool                    isShipCandidate{ false };
            bool                    eligible{ false };
            bool                    isDocked{ false };
            ShipTransitionDirection direction{ ShipTransitionDirection::kNone };
            ShipRejectReason        rejectReason{ ShipRejectReason::kDisabled };
            std::uint32_t           shipHandle{ 0 };
            std::uint32_t           shipFormId{ 0 };
            std::uint32_t           shipCellFormId{ 0 };
            RE::TESWorldSpace*      resolvedWs{ nullptr };
            RE::NiPoint3            resolvedPos{};
        };

        struct ShipWalkThroughContext
        {
            bool                        eligible{ false };
            bool                        isBoard{ false };
            bool                        isExit{ false };
            std::uint32_t               shipHandle{ 0 };
            std::uint32_t               shipFormId{ 0 };
            std::uint32_t               shipCellFormId{ 0 };
            std::uint32_t               linkedDoorFormId{ 0 };
            std::uint32_t               linkedDoorBaseFormId{ 0 };
            RE::TESWorldSpace*          resolvedWs{ nullptr };
            ShipWalkThroughRejectReason rejectReason{ ShipWalkThroughRejectReason::kDisabledByConfig };
        };

        static ShipSubSceneManager& GetSingleton();

        void InstallHooks();

        [[nodiscard]] ShipHookStatus GetStatus() const noexcept { return m_status; }

        // Door activation & horizontal bay walk-through evaluation
        [[nodiscard]] ShipDoorEvaluation     EvaluateDoorTransition(const Engine::DoorInfo& info, RE::PlayerCharacter* player) const;
        [[nodiscard]] ShipWalkThroughContext EvaluateWalkThroughForDoor(const Engine::DoorInfo& info, RE::PlayerCharacter* player) const;

        // Loading a ship's interior ahead for its bay, and keeping it while the bay stays open after an exit
        [[nodiscard]] bool PromoteOrPreMountForBayHold(
            std::uint32_t      shipHandle,
            std::uint32_t      shipFormId,
            RE::TESObjectCELL* shipInteriorCell);
        [[nodiscard]] bool TryPreMountForBayWalkThrough(
            std::uint32_t      shipHandle,
            std::uint32_t      shipFormId,
            RE::TESObjectCELL* shipInteriorCell);
        bool               DemoteToApproachOrDetach(
            std::uint32_t doorFormId,
            const char*   reason,
            bool          allowDemote);
        void               ArmDeferExitDetachForReturnBay(
            std::uint32_t shipHandle,
            std::uint32_t shipFormId,
            std::uint32_t shipCellFormId) noexcept;
        [[nodiscard]] bool ConsumeExitReturnBayRetained(
            std::uint32_t& outShipFormId,
            std::uint32_t& outShipCellFormId) noexcept;
        void               OnShipBoardCommitComplete(std::uint32_t shipCellFormId) noexcept;
        bool               DetachManagedSubSceneIfNeeded(const char* reason);
        [[nodiscard]] bool HasAnyManagedSubScene() const noexcept;
        [[nodiscard]] bool HasManagedSubSceneForCell(std::uint32_t cellFormId) const noexcept;

        // Transition arming handshake with ShipTransitionController
        void               ArmForDoorTransition(ArmedKind kind, double nowMs) noexcept;
        [[nodiscard]] bool ConsumeArmedForPositionPlayer(ArmedKind& outKind) noexcept;
        [[nodiscard]] bool IsScopedDockedCockpitActive(std::uint32_t& outDoorId, bool& outPreserveAutosave) const noexcept;
        void               OnPositionPlayerCompleted(
            double nowMs,
            bool   wasSeamlessShip,
            bool   wasLandedExit,
            double totalMs,
            double moveIntMs,
            double moveExtMs,
            bool   loadMenuOpened,
            bool   faderOpened);

        // Lifecycle
        void OnFrame(double nowMs, bool walkThroughBusy);
        void OnSpaceshipEditorMenuChanged() noexcept;
        void OnCellEvict(std::uint32_t cellFormId, const char* reason);
        void OnPreSave(double nowMs, const char* reason);
        void OnWorldTeardown(double nowMs, const char* reason);

    private:
        ShipSubSceneManager() = default;
        ~ShipSubSceneManager() = default;

        struct LiveLandedProbeContext
        {
            ShipEligibilityResult result{};
            std::uint32_t         shipHandle{ 0 };
            std::uint32_t         shipFormId{ 0 };
            std::uint32_t         shipCellFormId{ 0 };
            RE::TESWorldSpace*    resolvedWs{ nullptr };
            RE::NiPoint3          resolvedPos{};
        };

        struct LiveDockedProbeContext
        {
            ShipEligibilityResult result{};
            std::uint32_t         homeShipFormId{ 0 };
            std::uint32_t         partnerShipFormId{ 0 };
            std::uint32_t         sourceCellFormId{ 0 };
            std::uint32_t         destCellFormId{ 0 };
        };

        [[nodiscard]] LiveLandedProbeContext EvaluateLiveLandedProbe(
            ShipTransitionDirection            direction,
            RE::PlayerCharacter*               player,
            const Engine::DoorInfo*            doorInfo,
            const Engine::TeleportRequestView* directReq) const;

        [[nodiscard]] LiveDockedProbeContext EvaluateLiveDockedProbe(
            ShipTransitionDirection            direction,
            RE::PlayerCharacter*               player,
            const Engine::DoorInfo*            doorInfo,
            const Engine::TeleportRequestView* directReq) const;

        void ServiceApproachPreMount(double nowMs, bool walkThroughBusy);
        void ClearManagedTrackingLocked() noexcept;
        void ClearDeferExitTrackingLocked() noexcept;

        static void Hook_CockpitBoardSwapReq(void* playerSlot, Engine::TeleportRequestView* localReq);
        static void Hook_TakeoffExitSwapReq(void* playerSlot, Engine::TeleportRequestView* localReq);
        static void Hook_DockedCockpitBoardDoorTeleport(void* baseDoor, std::uint32_t doorRefHandle);
        static void Hook_SwitchExtDetachShipInterior(std::uint32_t shipHandle);

        ShipHookStatus m_status{};

        // Game-thread scoped handoff from Hook_DockedCockpitBoardDoorTeleport to Hook_SwapTeleportRequest
        bool          m_scopedDockedCockpitActive{ false };
        std::uint32_t m_scopedDockedCockpitDoorId{ 0 };
        bool          m_scopedDockedCockpitPreserveAutosave{ true };

        std::atomic<ArmedKind>     m_armedKind{ ArmedKind::kNone };
        std::atomic<double>        m_armedMs{ 0.0 };

        // The ship interior this plugin has loaded
        mutable std::mutex       m_managedMutex;
        ManagedSubSceneMode      m_managedMode{ ManagedSubSceneMode::kNone };
        ShipApproachPreMountKind m_managedApproachKind{ ShipApproachPreMountKind::kNone };
        std::uint32_t            m_managedShipHandle{ 0 };
        std::uint32_t            m_managedShipFormId{ 0 };
        std::uint32_t            m_managedShipCellFormId{ 0 };
        std::uint32_t            m_managedApproachDoorFormId{ 0 };
        double                   m_managedMountedMs{ 0.0 };

        bool          m_deferExitDetachActive{ false };
        std::uint32_t m_deferExitDetachShipHandle{ 0 };
        std::uint32_t m_deferExitDetachShipFormId{ 0 };
        std::uint32_t m_deferExitDetachCellFormId{ 0 };
        double        m_deferExitDetachArmedMs{ 0.0 };

        bool          m_exitReturnRetainedLast{ false };
        std::uint32_t m_exitReturnRetainedShipFormId{ 0 };
        std::uint32_t m_exitReturnRetainedCellFormId{ 0 };

        // Approach checks run ten times a second and remember the door they found (game thread only)
        double                   m_lastApproachEvalMs{ 0.0 };
        double                   m_lastPreSaveMs{ 0.0 };
        double                   m_lastWorldTeardownMs{ 0.0 };
        double                   m_lastPositionPlayerEndMs{ 0.0 };
        std::uint32_t            m_settlingFrames{ 0 };  // still to time after the last transition
        double                   m_settlingLastMs{ 0.0 };
        double                   m_settlingLongestMs{ 0.0 };
        std::uint32_t            m_cachedLandedDoorShipId{ 0 };
        std::uint32_t            m_cachedLandedDoorCellId{ 0 };
        std::uint32_t            m_cachedLandedDoorFormId{ 0 };
        double                   m_cachedLandedDoorScanMs{ 0.0 };
        std::uint32_t            m_cachedDockedDoorSrcCellId{ 0 };
        std::uint32_t            m_cachedDockedDoorPartnerId{ 0 };
        std::uint32_t            m_cachedDockedDoorFormId{ 0 };
        double                   m_cachedDockedDoorScanMs{ 0.0 };

        // Last approach decision, so each refusal is logged once instead of ten times a second (game thread only)
        std::uint32_t            m_lastApproachDoorId{ 0 };
        ShipApproachRejectReason m_lastApproachReason{ ShipApproachRejectReason::kEligible };

        std::atomic<std::uint64_t> m_completedCount{ 0 };

        using SwapTeleportFn = void (*)(void*, Engine::TeleportRequestView*);
        using DoorTeleportFn = void (*)(void*, std::uint32_t);
        using DetachShipByHandleFn = void (*)(std::uint32_t);

        static inline SwapTeleportFn       s_origCockpitBoardSwapReq{ nullptr };
        static inline SwapTeleportFn       s_origTakeoffExitSwapReq{ nullptr };
        static inline DoorTeleportFn       s_origDockedCockpitBoardDoorTeleport{ nullptr };
        static inline DetachShipByHandleFn s_origSwitchExtDetachShipInterior{ nullptr };
    };
}
