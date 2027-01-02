#include "DockedCrossing.h"

#include "DockedAirlock.h"
#include "EngineBindings.h"
#include "ShipSubSceneManager.h"

#include <cmath>
#include <mutex>
#include <optional>
#include <utility>

namespace OSF::Seamless::DockedCrossing
{
    namespace
    {
        struct Request
        {
            std::uint32_t targetCellId;
            double        askedMs;
        };

        // From when the player leaves one vessel until they are out of the chamber.
        struct Passage
        {
            std::uint32_t homeId;
            std::uint32_t partnerId;
            std::uint32_t spaceCellId;  // where a vessel is while the player is not in it
            std::uint32_t systemId;
            bool          isEntering;
            bool          isOrbitKept;
        };

        std::mutex             g_mutex;
        std::optional<Request> g_request;
        std::optional<Passage> g_passage;

        [[nodiscard]] std::optional<Passage> GetPassage()
        {
            std::scoped_lock lock{ g_mutex };
            return g_passage;
        }

        [[nodiscard]] bool IsOrbitLoaded()
        {
            const auto* const galaxy = Engine::GetGalaxyCell();
            return galaxy && galaxy->IsAttached();
        }

        [[nodiscard]] std::optional<Passage> StartPassage(RE::PlayerCharacter& player)
        {
            const auto        home = Engine::GetPlayerHomeShipSafe(&player);
            const auto* const partner = home ? Engine::GetDockedPartnerShipRef(home.get()) : nullptr;
            const auto        from = Engine::GetShipOfCell(player.parentCell);
            if (!partner || !from || (from != home && from.get() != partner) || !IsOrbitLoaded()) {
                return std::nullopt;
            }
            // The game has the vessel that the player is in wait elsewhere, and the other one is still in space.
            const auto* const spaceCell = from == home ? partner->parentCell : home->parentCell;
            const auto        systemId = Engine::GetActiveSystemId();
            const auto* const system = RE::TESForm::LookupByID(systemId);
            if (from->parentCell != Engine::GetGalaxyCell() || Engine::ClassifyInteriorCell(spaceCell) != InteriorCellKind::kSpaceCell ||
                !system || !system->Is(RE::FormType::kSTDT)) {
                return std::nullopt;
            }
            return Passage{
                .homeId = home->GetFormID(),
                .partnerId = partner->GetFormID(),
                .spaceCellId = spaceCell->GetFormID(),
                .systemId = systemId,
                .isEntering = true,
                .isOrbitKept = false,
            };
        }

        // Every request that OnAsked has seen ends here, unless one of the mod's ship moves takes over, which lowers the flags itself.
        // If the first one stayed up, no later move and no save would load behind a loading screen.
        void ResetLoadingFlags()
        {
            Engine::WriteGlobalSkipLoadingScreen(0u);
            Engine::ResetLoadingFlags();
        }

        // The caller holds the mutex. Once the player is in the chamber, the passage ends as they leave it, whatever moves them.
        [[nodiscard]] bool DropRequest()
        {
            if (g_passage && g_passage->isEntering) {
                g_passage.reset();
            }
            return std::exchange(g_request, std::nullopt).has_value();
        }

        void OnAsked(Engine::TeleportRequestView& request)
        {
            const auto* const player = RE::PlayerCharacter::GetSingleton();
            const bool        isEntering = DockedAirlock::IsChamber(request.interiorCell);
            if (!isEntering && (!player || !DockedAirlock::IsChamber(player->parentCell))) {
                return;  // a door of the game's own, or of another mod
            }
            ShipSubSceneManager::GetSingleton().DisarmTransition();
            // The game only sets this once the move is under way, and can start a loading screen before that.
            if (Engine::ReadGlobalLoadingScreenActive() == 0u && Engine::ReadGlobalSkipLoadingScreen() == 0u) {
                Engine::WriteGlobalSkipLoadingScreen(1u);
            }
            if (isEntering) {
                request.allowTravelAutosave = 0u;
            }
            std::scoped_lock lock{ g_mutex };
            g_request = Request{ .targetCellId = request.interiorCell->GetFormID(), .askedMs = Engine::NowMs() };
        }

        template <std::uint64_t Caller, std::ptrdiff_t Offset>
        struct AskForMove
        {
            static void Modified(void* playerSlot, Engine::TeleportRequestView* request)
            {
                if (request && request->interiorCell && request->skipLoadingScreen != 0u) {
                    OnAsked(*request);
                }
                Original(playerSlot, request);
            }

            static inline REL::THook Original{ REL::ID(Caller), Offset, Modified };
        };
        using AskToEnter = AskForMove<Engine::IDs::DoorHandleClose, Engine::Offsets::kDoorHandleCloseSwapReqCall>;
        using AskToLeave = AskForMove<Engine::IDs::DoorActivate, Engine::Offsets::kDoorActivateTransitionSwapCall>;

        // As an outer door shuts, the game takes along a player who stands behind it.
        struct IsBehindDoor
        {
            static bool Modified(RE::TESObjectREFR* player, RE::TESObjectREFR* door)
            {
                return Original(player, door) && (!door || DockedAirlock::MayTakeAlong(*door));
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::DoorHandleClose), Engine::Offsets::kDoorHandleCloseBoundCall, Modified };
        };

        // Where the vessel goes that the player leaves. For a direct boarding the game places it by the other one. The chamber
        // belongs to no vessel, and then it places it by something else, which can be far away.
        struct PlaceVesselInSpace
        {
            static void Modified(RE::TESObjectREFR* vessel, RE::TESObjectCELL** parent, RE::NiPoint3* position, RE::NiMatrix3* axes, bool useParent)
            {
                const auto passage = GetPassage();
                const auto vesselId = vessel ? vessel->GetFormID() : 0u;
                const bool isHome = passage && vesselId == passage->homeId;
                const bool isOurs = passage && passage->isEntering && !useParent && parent && !*parent && position && axes &&
                                    (isHome || vesselId == passage->partnerId) && IsOrbitLoaded();
                const auto* const other =
                    isOurs ? RE::TESForm::LookupByID<RE::TESObjectREFR>(isHome ? passage->partnerId : passage->homeId) : nullptr;
                if (!other || !other->parentCell || other->parentCell->GetFormID() != passage->spaceCellId) {
                    Original(vessel, parent, position, axes, useParent);
                    return;
                }

                *parent = other->parentCell;
                Original(vessel, parent, position, axes, true);
                if (*parent != other->parentCell) {
                    REX::ERROR("[DockedAirlock] The game places vessel 0x{:08X} somewhere else, which can undock it", vesselId);
                    return;
                }

                // The ship's own position is out of date while the player is in it, so the game's answer is the one to take. A
                // station never moves.
                constexpr float kFarthestDockedMeters = 4096.0f;
                const float     distance = position->GetDistance(other->GetPosition());
                if (!isHome || !std::isfinite(distance) || distance > kFarthestDockedMeters) {
                    *position = vessel->GetPosition();
                    RE::NiMatrix3 rotation{};
                    RE::NiQuaternion::EulerZXY(vessel->GetAngle()).ToMatrix(rotation);
                    *axes = rotation.Transpose();  // one of the vessel's axes in each row
                }
                REX::DEBUG("[DockedAirlock] Vessel 0x{:08X} stays docked at ({:.2f},{:.2f},{:.2f}), {:.1f} m from the other",
                    vesselId, position->x, position->y, position->z, distance);
                std::scoped_lock lock{ g_mutex };
                if (g_passage) {
                    g_passage->isOrbitKept = true;
                }
            }

            static inline REL::THook Original{
                REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntDockPlacementCall, Modified };
        };

        // Space stays loaded around both vessels while the player is in the chamber.
        struct LeaveOrbit
        {
            static void Modified(RE::TES* tes, std::uint32_t flags)
            {
                if (const auto passage = GetPassage(); passage && passage->isEntering && passage->isOrbitKept && flags == 0u) {
                    return;
                }
                Original(tes, flags);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntLeaveOrbitCall, Modified };
        };

        // Coming out of the chamber, the game looks for the star system and does not find it. It goes to Narion then, and the
        // vessels are no longer docked.
        struct ChangeSystem
        {
            static void Modified(std::uint32_t systemId, std::uint32_t vesselId)
            {
                constexpr std::uint32_t kNotFound = 0x0005E630u;  // NarionStar
                if (const auto passage = GetPassage(); systemId == kNotFound && passage && passage->isOrbitKept && !passage->isEntering &&
                                                       (vesselId == passage->homeId || vesselId == passage->partnerId)) {
                    const auto* const vessel = RE::TESForm::LookupByID<RE::TESObjectREFR>(vesselId);
                    const bool        isInPlace = vessel && vessel->parentCell && vessel->parentCell->GetFormID() == passage->spaceCellId;
                    if (isInPlace && Engine::GetActiveSystemId() == passage->systemId) {
                        systemId = passage->systemId;
                    } else {
                        REX::WARN("[DockedAirlock] Vessel 0x{:08X} or the star system has changed, so the game decides where it goes", vesselId);
                    }
                }
                Original(systemId, vesselId);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToSpaceSystem), Engine::Offsets::kMoveSpaceChangeSystemCall, Modified };
        };

        // The way out of the chamber to another world, as by a script. OnSwitchCell does the same for interiors.
        struct SetWorldSpace
        {
            static void Modified(RE::TES* tes, RE::TESWorldSpace* worldSpace)
            {
                OnSwitchCell(false);
                Original(tes, worldSpace);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntSetWorldSpaceCall, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<AskToEnter, AskToLeave, IsBehindDoor, PlaceVesselInSpace, LeaveOrbit, ChangeSystem, SetWorldSpace>();
    }

    bool CanStart(RE::PlayerCharacter& player)
    {
        return StartPassage(player).has_value();
    }

    bool IsPending()
    {
        std::scoped_lock lock{ g_mutex };
        return g_request.has_value();
    }

    void OnFrame(double nowMs)
    {
        {
            std::scoped_lock lock{ g_mutex };
            if (!g_request || !IsMoveRequestStale(nowMs - g_request->askedMs)) {
                return;
            }
            (void)DropRequest();
        }
        ResetLoadingFlags();
        REX::WARN("[DockedAirlock] The game has not moved the player");
    }

    void OnSwitchCell(bool isOrbitNew)
    {
        {
            std::scoped_lock lock{ g_mutex };
            if (!g_passage || g_passage->isEntering) {
                return;
            }
            const bool isOrbitKept = g_passage->isOrbitKept;
            g_passage.reset();
            if (!isOrbitKept || isOrbitNew) {
                return;
            }
        }
        // The game would have done this on the way into the chamber.
        Engine::UnloadOrbit();
        REX::DEBUG("[DockedAirlock] The player has left the chamber for somewhere else");
    }

    void Forget()
    {
        bool wasAsked = false;
        {
            std::scoped_lock lock{ g_mutex };
            wasAsked = DropRequest();
            g_passage.reset();
        }
        if (wasAsked) {
            ResetLoadingFlags();
        }
    }

    Move::Move(RE::PlayerCharacter* player, bool isShipMove)
    {
        const auto* const pending = player ? Engine::GetPendingTeleport(*player) : nullptr;
        if (!pending) {
            return;
        }
        bool isReplaced = false;
        {
            const auto       targetCellId = pending->interiorCell ? pending->interiorCell->GetFormID() : 0u;
            std::scoped_lock lock{ g_mutex };
            m_isOurs = g_request && g_request->targetCellId == targetCellId;
            isReplaced = !m_isOurs && DropRequest();
        }
        if (isReplaced && !isShipMove) {
            ResetLoadingFlags();
        }
        if (m_isOurs && DockedAirlock::IsChamber(pending->interiorCell)) {
            const auto passage = StartPassage(*player);
            if (!passage) {
                REX::ERROR("[DockedAirlock] The vessels have changed since the door was used, which can undock them");
            }
            std::scoped_lock lock{ g_mutex };
            g_passage = passage;
        }
    }

    void Move::Finish(bool isMoved)
    {
        if (!m_isOurs) {
            return;
        }
        {
            std::scoped_lock lock{ g_mutex };
            if (!isMoved) {
                if (g_request) {
                    g_request->askedMs = Engine::NowMs();
                }
                return;
            }
            g_request.reset();
            if (g_passage && g_passage->isEntering) {
                g_passage->isEntering = false;
                if (!g_passage->isOrbitKept) {
                    g_passage.reset();
                }
            }
        }
        ResetLoadingFlags();
    }
}
