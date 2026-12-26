#pragma once

#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace OSF::Seamless
{
    class ShipSubSceneManager
    {
    public:
        enum class ManagedSubSceneMode : std::uint8_t
        {
            kNone = 0,
            kPreMountedForBoard,
            kRetainedForReturnBay,
            kApproach  // m_managedApproachKind says which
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
            RE::TESWorldSpace*      resolvedWs{ nullptr };
        };

        struct ShipWalkThroughContext
        {
            bool                        eligible{ false };
            bool                        isBoard{ false };
            std::uint32_t               shipHandle{ 0 };
            std::uint32_t               shipFormId{ 0 };
            RE::TESWorldSpace*          resolvedWs{ nullptr };
            ShipWalkThroughRejectReason rejectReason{ ShipWalkThroughRejectReason::kDisabledByConfig };
        };

        static ShipSubSceneManager& GetSingleton();

        [[nodiscard]] static bool AreHooksInstalled();

        // Door activation & horizontal bay walk-through evaluation
        [[nodiscard]] ShipDoorEvaluation     EvaluateDoorTransition(const Engine::DoorInfo& info, RE::PlayerCharacter* player) const;
        [[nodiscard]] ShipWalkThroughContext EvaluateWalkThroughForDoor(const Engine::DoorInfo& info, RE::PlayerCharacter* player) const;

        // Loading a ship's interior ahead for its bay, and keeping it while the bay stays open after an exit
        [[nodiscard]] bool PromoteOrPreMountForBayHold(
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
        [[nodiscard]] bool ConsumeExitReturnBayRetained() noexcept;
        void               OnShipBoardCommitComplete(std::uint32_t shipCellFormId) noexcept;
        bool               DetachManagedSubSceneIfNeeded(const char* reason);
        [[nodiscard]] bool HasAnyManagedSubScene() const noexcept;
        [[nodiscard]] bool HasManagedSubSceneForCell(std::uint32_t cellFormId) const noexcept;

        // Has the next PositionPlayer run without a loading screen. Taking the direction it was armed for disarms it, and
        // kNone means that it was not.
        void                                  ArmTransition(ShipTransitionDirection direction, double nowMs) noexcept;
        [[nodiscard]] ShipTransitionDirection TakeArmedTransition() noexcept;
        void                                  DisarmTransition() noexcept;
        [[nodiscard]] bool                    IsScopedDockedCockpitActive(std::uint32_t& outDoorId, bool& outPreserveAutosave) const noexcept;
        void                                  OnPositionPlayerCompleted(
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

        struct Hooks;

        struct LiveLandedProbeContext
        {
            ShipEligibilityResult result{};
            std::uint32_t         shipHandle{ 0 };
            std::uint32_t         shipFormId{ 0 };
            std::uint32_t         shipCellFormId{ 0 };
            RE::TESWorldSpace*    resolvedWs{ nullptr };
        };

        struct LiveDockedProbeContext
        {
            ShipEligibilityResult result{};
            std::uint32_t         homeShipFormId{ 0 };
            std::uint32_t         partnerShipFormId{ 0 };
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

        void ArmCockpitTransition(
            Engine::TeleportRequestView& request,
            ShipTransitionDirection      direction,
            bool                         preserveTravelAutosave) noexcept;
        void ServiceApproachPreMount(double nowMs, bool walkThroughBusy);
        // Unloads the interiors that were still loading when they were given up
        void ServicePendingUnloads(double nowMs);
        // True when that interior was waiting to be unloaded. It now stays.
        bool TakeBackPendingUnload(std::uint32_t shipCellFormId);
        void ClearManagedTrackingLocked() noexcept;
        void ClearDeferExitTrackingLocked() noexcept;

        struct PendingUnload
        {
            std::uint32_t shipHandle{ 0 };
            std::uint32_t shipFormId{ 0 };
            std::uint32_t shipCellFormId{ 0 };
            double        mountRequestedMs{ 0.0 };
        };

        // Game-thread scoped handoff from the docked boarding hook to the controller's SwapTeleportRequest hook
        bool          m_scopedDockedCockpitActive{ false };
        std::uint32_t m_scopedDockedCockpitDoorId{ 0 };
        bool          m_scopedDockedCockpitPreserveAutosave{ true };

        std::atomic<ShipTransitionDirection> m_armedDirection{ ShipTransitionDirection::kNone };
        std::atomic<double>                  m_armedMs{ 0.0 };

        // The ship interior this plugin has loaded
        mutable std::mutex       m_managedMutex;
        ManagedSubSceneMode      m_managedMode{ ManagedSubSceneMode::kNone };
        ShipApproachPreMountKind m_managedApproachKind{ ShipApproachPreMountKind::kNone };
        std::uint32_t            m_managedShipHandle{ 0 };
        std::uint32_t            m_managedShipFormId{ 0 };
        std::uint32_t            m_managedShipCellFormId{ 0 };
        std::uint32_t            m_managedApproachDoorFormId{ 0 };
        double                   m_managedMountedMs{ 0.0 };

        std::vector<PendingUnload> m_pendingUnloads;

        bool          m_deferExitDetachActive{ false };
        std::uint32_t m_deferExitDetachShipHandle{ 0 };
        std::uint32_t m_deferExitDetachShipFormId{ 0 };
        std::uint32_t m_deferExitDetachCellFormId{ 0 };
        double        m_deferExitDetachArmedMs{ 0.0 };

        bool          m_exitReturnRetainedLast{ false };

        // Approach checks run ten times a second and remember the doors they found (game thread only)
        double                   m_lastApproachEvalMs{ 0.0 };
        double                   m_lastPreSaveMs{ 0.0 };
        double                   m_lastWorldTeardownMs{ 0.0 };
        double                   m_lastPositionPlayerEndMs{ 0.0 };
        std::uint32_t            m_settlingFrames{ 0 };  // still to time after the last transition
        double                   m_settlingLastMs{ 0.0 };
        double                   m_settlingLongestMs{ 0.0 };
        std::uint32_t            m_landedEntrancesShipId{ 0 };
        std::uint32_t            m_landedEntrancesCellId{ 0 };
        double                   m_landedEntrancesScanMs{ 0.0 };
        std::uint32_t            m_cachedDockedDoorSrcCellId{ 0 };
        std::uint32_t            m_cachedDockedDoorPartnerId{ 0 };
        std::uint32_t            m_cachedDockedDoorFormId{ 0 };
        double                   m_cachedDockedDoorScanMs{ 0.0 };

        std::vector<std::uint32_t> m_landedEntranceIds;  // the doors into the player's own landed ship (game thread only)

        // Last approach decision, so each refusal is logged once instead of ten times a second (game thread only)
        std::uint32_t            m_lastApproachDoorId{ 0 };
        ShipApproachRejectReason m_lastApproachReason{ ShipApproachRejectReason::kEligible };

        // Has the next approach check look for the entrances again. Events set it, and those can come on other threads.
        std::atomic<bool> m_landedEntrancesOutdated{ false };

        std::atomic<std::uint64_t> m_completedCount{ 0 };
    };
}
