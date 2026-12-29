#pragma once

#include "DoorwayMath.h"
#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>

namespace OSF::Seamless
{
    class ShipTransitionController final :
        public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
        public RE::BSTEventSink<RE::SaveLoadEvent>,
        public RE::BSTEventSink<RE::GameResetEvent>,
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
        [[nodiscard]] bool                 IsInMenuOrLoading() const;

        // Every bay and ladder hatch that stands open. Only one can be, as the mod loads only one ship ahead: without the ship
        // there is no floor behind its door.
        void ShutOpenBaysAtOnce(const char* reason);
        void ShutOpenDoorsAtOnce(const char* reason);  // without the ramp of an airlock

        // What the use key does at a door while a walk-in bay stands open.
        [[nodiscard]] bool         IsWalkInBayOpen() const;
        [[nodiscard]] BayDoorPress GetBayDoorPress(std::uint32_t doorId, Vec3 playerPos) const;

        // What the door of a shut walk-in bay has to wait for. That is the ramp, if the player wants an airlock and the air
        // outside is unsafe, or else the ship, if it has not loaded yet. A very large one takes longer than the way to the door,
        // and in performance mode every ship only starts to load now. True when the press has been dealt with: the door opens
        // by itself afterwards.
        [[nodiscard]] bool PrepareBay(RE::TESObjectREFR& door, RE::PlayerCharacter& player);
        // For a ship that the caller has asked to load. The door is used again once it is there. False when it can open right
        // away.
        [[nodiscard]] bool WaitForShip(std::uint32_t doorId, std::uint32_t shipCellId);
        [[nodiscard]] bool IsWaitingForShip(std::uint32_t doorId) const;

        // Someone on their way through a landing bay, from the door they leave by (A) to the one they come out of (B). Both
        // stand open from before until after it, because their leaves swing to different sides and a change would be seen.
        struct BayCrossing
        {
            bool                              isBoard{ false };  // into the ship, otherwise out of it
            std::uint32_t                     doorAFormId{ 0 };
            std::uint32_t                     doorBFormId{ 0 };
            std::uint32_t                     sourceWorldSpaceFormId{ 0 };
            std::uint32_t                     destCellFormId{ 0 };
            std::uint32_t                     shipHandle{ 0 };
            std::uint32_t                     shipFormId{ 0 };
            Vec3                              target{};
            float                             heading{ 0.0f };
            float                             aimPitch{ 0.0f };
            Vec3                              velocity{};      // as seen from the far side
            std::optional<Vec3>               hatchLanding{};  // through a ladder hatch, which has no door B: the spot beside it there
            std::optional<float>              fallStartZ{};    // through it without climbing: the height they fell from, as seen from there
            DoorwayFrame                      frame{};
            Engine::ThirdPersonCameraSnapshot camSnap{};
            double                            requestedMs{ 0.0 };  // when the game last had the chance to make the move
        };

        // Where the player comes out and how they move and look there. The caller adds the doors and the ship.
        [[nodiscard]] static BayCrossing StartCrossing(
            const RE::PlayerCharacter& player, const RE::NiPoint3& playerPos, const DoorwayFrame& frame);

        // False when the game does not make this move, or only with a loading screen. Otherwise LadderHatch hears of its end.
        [[nodiscard]] bool GoThroughHatch(const BayCrossing& crossing, RE::TESObjectREFR& hatch, RE::PlayerCharacter& player);

        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::SaveLoadEvent& event, RE::BSTEventSource<RE::SaveLoadEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::GameResetEvent& event, RE::BSTEventSource<RE::GameResetEvent>*) override;
        RE::BSEventNotifyControl ProcessEvent(const RE::TESLoadGameEvent& event, RE::BSTEventSource<RE::TESLoadGameEvent>*) override;

    private:
        ShipTransitionController() = default;
        ~ShipTransitionController() override = default;

        struct Hooks;
        [[nodiscard]] static bool AreHooksInstalled();

        // Takes over what the player has changed in the menu, once nothing is open that counts on it.
        void ApplyChosenSettings();

        // Horizontal bay walk-through & arrival Door B servicing (game thread only)
        [[nodiscard]] BayHoldResult TryEnterBayWalkThroughHold(
            RE::TESObjectREFR*      doorRef,
            const Engine::DoorInfo& info,
            RE::PlayerCharacter*    player,
            double                  nowMs);
        void ServiceWalkThrough(double nowMs);
        void ServiceArrivalDoor(double nowMs);
        void ServiceAirlock(double nowMs);
        void ServiceWaitingDoor(double nowMs);
        [[nodiscard]] bool MustWaitForShip(std::uint32_t shipCellId) const;

        // The far door of a bay that is held open, which the player sees through the near one
        struct FarDoor
        {
            enum class State : std::uint8_t
            {
                kShut,  // it may not have loaded yet
                kOpening,
                kOpen,
                kHidden,  // it would not open, so it is hidden until the player is through
            };

            State  state{ State::kShut };
            float  shutPose{ 0.0f };
            double openedMs{ 0.0 };
        };
        static void AdvanceFarDoor(std::uint32_t doorFormId, FarDoor& farDoor, double elapsedMs);

        // Once the game has moved the player. Shuts both doors and returns false when door B cannot be open.
        [[nodiscard]] static bool KeepDoorsOpen(const BayCrossing& crossing, bool canBeOpen);
        // The game can refuse the move that a crossing waits for.
        void GiveUpStaleCrossing(double nowMs);
        void AbandonCrossing(const char* reason);
        void ServiceDeferredTravelAutosave(double nowMs);
        // The doorway of the bay that is held open, as seen from the player's side. Not valid if there is none.
        [[nodiscard]] DoorwayFrame GetOpenBayFrameLocked() const;
        // Before a save or a load. A save would keep the player under the floor if the door were closed on them, and a load
        // that the game then refuses would leave them there.
        void StepOutOfOpenBay();

        // Bays with a solid outer hull shell across the doorway (vanilla Stroud Stability Pro, Stroud SPE 134LSE A).
        // The shell has to be passable while the bay is open, and hidden while the camera sees its back. In third person
        // that is still so after the player has walked out.
        void OpenUncutBayHull(std::uint32_t hullFormId, bool viewedFromInside, const char* reason);
        void SetUncutBayHullHidden(bool hidden);
        void KeepUncutBayHullHidden();
        void RestoreUncutBayHull(const char* reason);

        // The far door of a bay shuts the way the near one does. While they swing, the player still sees through both, so the
        // Stroud shell is solid but not shown yet, and the travel autosave waits, as it would unload the ship.
        void ShutFarSide(std::uint32_t farDoorFormId, bool instant, const char* reason);
        void ServiceShuttingBay(double nowMs);

        // Core transition commit orchestrator
        bool HandlePositionPlayer(RE::PlayerCharacter* player, const REL::THook<bool(RE::PlayerCharacter*)>& original);
        // Only HandleOpen comes from the game's virtual call. Immediate passage and completed crossings
        // call the captured predecessor directly, bypassing any hooks installed after ours.
        void GoThroughDoor(void* self, RE::TESObjectREFR* doorRef, RE::PlayerCharacter* player, DoorUse use);
        // As soon as the player's use of a door starts to open it. False when it does not open.
        bool HoldOpeningDoor(RE::TESObjectREFR& door, RE::PlayerCharacter& player);
        // For a door that is no longer held open for the player to go through.
        void ShutHeldDoor(RE::TESObjectREFR* door, bool instant, bool playSfx);

        struct WalkThroughSession
        {
            bool               active{ false };
            bool               swingHandled{ false };
            std::uint32_t      doorFormId{ 0 };
            std::uint32_t      linkedDoorFormId{ 0 };
            FarDoor            farDoor{};
            std::uint32_t      sourceCellFormId{ 0 };
            std::uint32_t      sourceWorldSpaceFormId{ 0 };
            std::uint32_t      destCellFormId{ 0 };
            std::uint32_t      destWorldSpaceFormId{ 0 };
            std::uint32_t      shipHandle{ 0 };
            std::uint32_t      shipFormId{ 0 };
            bool               isBoard{ false };
            DoorwayFrame       frame{};
            double             lastTickMs{ 0.0 };
            double             elapsedActiveMs{ 0.0 };
        };

        struct WaitingDoor
        {
            std::uint32_t   doorFormId{ 0 };
            std::uint32_t   shipCellFormId{ 0 };
            DelayedBoarding boarding{};
            double          lastTickMs{ 0.0 };
        };

        // Puts the player where they were meant to go once the game has moved them.
        static void FinishBayCrossing(RE::PlayerCharacter& player, const BayCrossing& crossing, bool isDoorBOpen);
        static void FinishHatchCrossing(RE::PlayerCharacter& player, const BayCrossing& crossing);

        // The crossing while the game moves the player
        struct ActiveCommitContext
        {
            bool          active{ false };
            BayCrossing   crossing{};
            bool          camSynced{ false };
            bool          openedDoorB{ false };
            bool          shipReturnRetained{ false };
        };

        struct ArrivalDoorWatch
        {
            bool          active{ false };
            bool          isExterior{ false };
            bool          detachShipSubSceneOnClose{ false };
            bool          returnWalkArmed{ false };
            std::uint32_t doorFormId{ 0 };
            std::uint32_t partnerDoorFormId{ 0 };
            std::uint32_t cellFormId{ 0 };
            std::uint32_t worldSpaceFormId{ 0 };
            std::uint32_t partnerWorldSpaceFormId{ 0 };
            std::uint32_t shipHandle{ 0 };
            std::uint32_t shipFormId{ 0 };
            Vec3          doorPos{};
            DoorwayFrame  flippedFrame{};
            double        lastTickMs{ 0.0 };
            double        elapsedActiveMs{ 0.0 };
        };

        mutable std::mutex          m_stateMutex;
        std::optional<WaitingDoor>  m_waitingDoor;
        bool                        m_isUsingWaitingDoor{ false };  // on the game thread
        WalkThroughSession          m_walkThrough{};
        std::optional<BayCrossing>  m_pendingCrossing;  // from the last step up to the move itself
        ActiveCommitContext         m_activeCommit{};
        ArrivalDoorWatch            m_arrivalDoor{};
        DeferredTravelAutosaveState m_deferredAutosave{};
        std::uint32_t               m_suppressedStaleHandleOpenDoorId{ 0 };
        double                      m_suppressedStaleHandleOpenUntilMs{ 0.0 };
        double                      m_bayIsShutAtMs{ 0.0 };  // 0 while no bay is swinging shut

        // Scoped HandleOpen -> SwapTeleportRequest flags (game thread only)
        bool m_inScopedNoFadeActivation{ false };
        bool m_swappedSkipLoading{ false };

        // The door the player leaves by, until the game has moved them. A reset can clear it from another thread.
        std::atomic<std::uint32_t> m_swappedDoorFormId{ 0 };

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

        std::atomic<std::uint32_t> m_openUncutBayHullFormId{ 0 };
        std::atomic<bool>          m_isUncutBayHullHidden{ false };
    };
}
