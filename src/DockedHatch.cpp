#include "DockedHatch.h"

#include "HatchLid.h"
#include "HatchPolicy.h"
#include "ShipSubSceneManager.h"
#include "ShipTransitionController.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <utility>

namespace OSF::Seamless::DockedHatch
{
    namespace
    {
        // The hatch that the player is leaving by
        struct Departure
        {
            std::uint32_t  hatchId;
            std::uint32_t  cellId;  // where the player is
            HatchDeparture hatch;
        };

        struct ShuttingLid
        {
            std::uint32_t  hatchId;
            HatchLidMotion lid;
        };

        // The door on the other side, from when the game is asked to move the player until it has
        struct Arrival
        {
            std::uint32_t doorHandle{ 0u };
            std::uint32_t cellId{ 0u };
        };

        std::optional<Departure>   g_departure;
        std::optional<ShuttingLid> g_shutting;
        Arrival                    g_arrival;
        double                     g_lastFrameMs{ 0.0 };
        std::atomic<bool>          g_isForgotten{ false };

        // Every way in from the game thread starts here.
        void DropIfForgotten()
        {
            if (g_isForgotten.exchange(false)) {
                g_departure.reset();
                g_shutting.reset();
                g_arrival = {};
            }
        }

        [[nodiscard]] const HatchParts* FindParts(const RE::TESObjectREFR& door)
        {
            const auto base = door.GetBaseObject();
            return base ? FindDockingHatchParts(base->GetFormID()) : nullptr;
        }

        // False when the hatch is no longer loaded.
        bool ShowLid(std::uint32_t hatchId, const HatchLidPose& pose)
        {
            auto* const       hatch = RE::TESForm::LookupByID<RE::TESObjectREFR>(hatchId);
            const auto* const parts = hatch && !hatch->IsDisabled() && !hatch->IsDeleted() ? FindParts(*hatch) : nullptr;
            return parts && Engine::SetHatchLidPose(hatch, *parts, pose);
        }

        void StartShutting(std::uint32_t hatchId, HatchLidMotion lid)
        {
            constexpr float kStaysOpenSec = 0.25f;  // so the player sees where they came from
            if (g_shutting && g_shutting->hatchId != hatchId) {
                (void)ShowLid(g_shutting->hatchId, {});
            }
            lid.Close(kStaysOpenSec);
            (void)ShowLid(hatchId, lid.Pose());
            g_shutting = ShuttingLid{ hatchId, lid };
        }

        // Nobody stands in the air above an open hole, so the lid of a hatch in the floor stays shut below the player.
        [[nodiscard]] bool IsStandingOnLid(const RE::TESObjectREFR& hatch, const HatchParts& parts, const RE::PlayerCharacter& player)
        {
            constexpr float kLidRadiusMeters = 0.95f;
            constexpr float kFloorMeters = 1.0f;
            const auto      off = player.GetPosition() - hatch.GetPosition();
            return !parts.hinge && std::hypot(off.x, off.y) < kLidRadiusMeters && std::fabs(off.z) < kFloorMeters;
        }
    }

    void Open(const Engine::DoorInfo& door, RE::PlayerCharacter& player)
    {
        DropIfForgotten();
        const auto* const parts = FindDockingHatchParts(door.baseFormId);
        if (!parts || g_departure || !player.parentCell || IsStandingOnLid(*door.doorRef, *parts, player)) {
            return;
        }
        const auto way = ShipSubSceneManager::GetSingleton().EvaluateDoorTransition(door, &player);
        if (!way.isDocked || !way.eligible) {
            return;
        }

        HatchLidMotion lid;
        if (g_shutting && g_shutting->hatchId == door.doorFormId) {
            lid = g_shutting->lid;
            g_shutting.reset();
        } else if (!Engine::IsHatchLidAtRest(door.doorRef, *parts)) {
            REX::WARN("[DockedHatch] The lid of hatch 0x{:08X} cannot open, so only the game's own clip plays", door.doorFormId);
            return;
        }
        g_departure = Departure{ door.doorFormId, player.parentCell->GetFormID(), HatchDeparture{ lid } };
        REX::INFO("[DockedHatch] OPENING hatch=0x{:08X}", door.doorFormId);
    }

    bool IsOpening(std::uint32_t doorId)
    {
        DropIfForgotten();
        return g_departure && g_departure->hatchId == doorId;
    }

    bool HoldSwitch(const Engine::DoorInfo& door)
    {
        if (IsOpening(door.doorFormId) && !g_departure->hatch.IsSwitching()) {
            g_departure->hatch.SetGameReady();
            return true;
        }
        g_arrival = { door.linkedDoorHandle, door.destCellFormId };
        return false;
    }

    RE::TESObjectREFR* OnFrame(double nowMs)
    {
        constexpr double kLongestFrameSec = 0.1;
        DropIfForgotten();
        const auto passedSec =
            static_cast<float>(std::clamp((nowMs - std::exchange(g_lastFrameMs, nowMs)) / 1000.0, 0.0, kLongestFrameSec));
        if (!IsLidMoving() || ShipTransitionController::GetSingleton().IsInMenuOrLoading()) {
            return nullptr;
        }

        if (g_shutting) {
            g_shutting->lid.Advance(passedSec);
            if (!ShowLid(g_shutting->hatchId, g_shutting->lid.Pose()) || g_shutting->lid.IsClosed()) {
                g_shutting.reset();
            }
        }
        if (!g_departure) {
            return nullptr;
        }

        const std::uint32_t hatchId = g_departure->hatchId;
        const auto* const   player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->parentCell || player->parentCell->GetFormID() != g_departure->cellId) {
            // Something else has moved the player, who must not be taken through the hatch from there.
            (void)ShowLid(hatchId, {});
            g_departure.reset();
            return nullptr;
        }
        const auto step = g_departure->hatch.Advance(passedSec);
        if (step == HatchDeparture::Step::kGiveUp) {
            StartShutting(hatchId, g_departure->hatch.Lid());
            g_departure.reset();
            return nullptr;
        }
        // The game's own clip turns the latch.
        (void)ShowLid(hatchId, { .slideMeters = g_departure->hatch.Lid().Pose().slideMeters });
        return step == HatchDeparture::Step::kSwitch ? RE::TESForm::LookupByID<RE::TESObjectREFR>(hatchId) : nullptr;
    }

    void OnPlayerMoved(const RE::PlayerCharacter& player, bool isSeamless)
    {
        DropIfForgotten();
        const auto arrival = std::exchange(g_arrival, {});
        if (const auto departure = std::exchange(g_departure, std::nullopt)) {
            (void)ShowLid(departure->hatchId, {});
        }
        if (!isSeamless || !player.parentCell || player.parentCell->GetFormID() != arrival.cellId) {
            return;
        }
        const auto        hatch = Engine::ResolveLinkedDoor(arrival.doorHandle);
        const auto* const parts = hatch ? FindParts(*hatch) : nullptr;
        if (!parts || IsStandingOnLid(*hatch, *parts, player) || !Engine::IsHatchLidAtRest(hatch.get(), *parts)) {
            return;
        }
        HatchLidMotion lid;
        lid.Open();
        lid.Advance(10.0f);  // all the way
        StartShutting(hatch->GetFormID(), lid);
        REX::INFO("[DockedHatch] SHUTTING hatch=0x{:08X} behind the player", hatch->GetFormID());
    }

    bool IsLidMoving()
    {
        return g_departure || g_shutting;
    }

    RE::TESObjectREFR* SnapShut(const char* reason)
    {
        DropIfForgotten();
        if (const auto shutting = std::exchange(g_shutting, std::nullopt)) {
            (void)ShowLid(shutting->hatchId, {});
        }
        if (!g_departure || g_departure->hatch.IsSwitching()) {
            return nullptr;  // once it switches, the game is moving the player already
        }
        const std::uint32_t hatchId = g_departure->hatchId;
        g_departure.reset();
        (void)ShowLid(hatchId, {});
        REX::INFO("[DockedHatch] SHUT hatch=0x{:08X} before the player went through, reason='{}'", hatchId, reason);
        return RE::TESForm::LookupByID<RE::TESObjectREFR>(hatchId);
    }

    void Forget()
    {
        g_isForgotten.store(true);
    }
}
