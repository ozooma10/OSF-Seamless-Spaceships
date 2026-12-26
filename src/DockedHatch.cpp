#include "DockedHatch.h"

#include "Config.h"
#include "HatchLid.h"
#include "HatchMath.h"
#include "HatchPolicy.h"
#include "HatchPrompt.h"
#include "LadderClimb.h"
#include "ShipSubSceneManager.h"
#include "ShipTransitionController.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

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
            bool           isClimbing{ false };  // or about to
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
        std::vector<std::uint32_t> g_climbableHatchIds;  // those that are not solid because of a climb
        double                     g_lastFrameMs{ 0.0 };
        std::atomic<bool>          g_isForgotten{ false };

        // Every way in from the game thread starts here.
        void DropIfForgotten()
        {
            if (g_isForgotten.exchange(false)) {
                g_departure.reset();
                g_shutting.reset();
                g_arrival = {};
                g_climbableHatchIds.clear();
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

        [[nodiscard]] RE::TESObjectREFR* FindLoadedHatch(std::uint32_t hatchId)
        {
            auto* const hatch = RE::TESForm::LookupByID<RE::TESObjectREFR>(hatchId);
            return hatch && !hatch->IsDisabled() && !hatch->IsDeleted() && hatch->Get3D(false) ? hatch : nullptr;
        }

        // The climb leads through the lid, and the game holds a climber closer to the ladder than its collision would let them.
        // Lid and ladder are one body.
        void MakeClimbable(RE::TESObjectREFR& hatch, const HatchParts& parts)
        {
            const std::uint32_t hatchId = hatch.GetFormID();
            if (!std::ranges::contains(g_climbableHatchIds, hatchId) &&
                Engine::SetNodeCollisionSuppressed(&hatch, parts.collision, true)) {
                g_climbableHatchIds.push_back(hatchId);
            }
        }

        // False while the player is in the way, or while the hatch is not loaded.
        [[nodiscard]] bool TryMakeSolid(std::uint32_t hatchId, const RE::PlayerCharacter& player)
        {
            auto* const       hatch = FindLoadedHatch(hatchId);
            const auto* const parts = hatch ? FindParts(*hatch) : nullptr;
            if (!parts) {
                return !RE::TESForm::LookupByID(hatchId);  // it is gone with its ship
            }
            if (player.parentCell == hatch->parentCell) {
                const auto hatchPos = ToVec3(hatch->GetPosition());
                const auto pos = ToVec3(player.GetPosition());
                if (IsUpInShaft(pos.z - hatchPos.z, true) || !IsClearOfLadder(hatchPos, hatch->GetAngleZ(), pos)) {
                    return false;
                }
            }
            // The game may have loaded the model anew in the meantime.
            return Engine::GetCollisionFilter(hatch, parts->collision).has_value() ||
                   Engine::SetNodeCollisionSuppressed(hatch, parts->collision, false);
        }

        // Their ship may be unloaded right after the player has left it, so this goes on until they are there again.
        void MakeSolidAgain(const RE::PlayerCharacter& player)
        {
            std::erase_if(g_climbableHatchIds, [&](std::uint32_t hatchId) { return TryMakeSolid(hatchId, player); });
        }

        [[nodiscard]] bool CanClimb(const RE::TESObjectREFR& hatch, const HatchParts& parts, const RE::PlayerCharacter& player)
        {
            constexpr float kFarthestMeters = 4.0f;  // [E] does not reach as far, but a script can use the hatch from anywhere
            const auto      off = player.GetPosition() - hatch.GetPosition();
            return parts.ladder && ConfigManager::GetSingleton().Get().ship.ladderHatchClimb && !Engine::IsPlayerInCombat(&player) &&
                   !HatchPrompt::IsClimbSkipped(hatch.GetFormID()) && LadderClimb::IsUpright(hatch) &&
                   std::hypot(off.x, off.y) <= kFarthestMeters;
        }

        void SetClimbing(bool isClimbing)
        {
            g_departure->isClimbing = isClimbing;
            g_departure->hatch.SetClimbing(isClimbing);
        }

        // False once the player has let go of the ladder. When the game does not start the climb, the hatch takes them across
        // without one.
        [[nodiscard]] bool ServeClimb(RE::TESObjectREFR& hatch, const HatchParts& parts, RE::PlayerCharacter& player)
        {
            const float up = player.GetPosition().z - hatch.GetPosition().z;
            switch (LadderClimb::Advance(player)) {
            case LadderClimb::Progress::kWaiting:
                return true;
            case LadderClimb::Progress::kUnderWay:
                MakeClimbable(hatch, parts);
                return true;
            case LadderClimb::Progress::kEnded:
                SetClimbing(false);
                return up >= parts.ladder->leaveMeters;
            case LadderClimb::Progress::kNone:
            case LadderClimb::Progress::kRefused:
                SetClimbing(false);
                return true;
            }
            return true;
        }

        void StopClimb()
        {
            if (g_departure && g_departure->isClimbing) {
                LadderClimb::Stop();
                SetClimbing(false);
            }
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
        if (CanClimb(*door.doorRef, *parts, player)) {
            LadderClimb::Request(door.doorFormId, *parts->ladder);
            SetClimbing(true);
        }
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

    FrameResult OnFrame(double nowMs)
    {
        constexpr double kLongestFrameSec = 0.1;
        DropIfForgotten();
        const auto passedSec =
            static_cast<float>(std::clamp((nowMs - std::exchange(g_lastFrameMs, nowMs)) / 1000.0, 0.0, kLongestFrameSec));
        if ((!IsLidMoving() && g_climbableHatchIds.empty()) || ShipTransitionController::GetSingleton().IsInMenuOrLoading()) {
            return {};
        }

        if (g_shutting) {
            g_shutting->lid.Advance(passedSec);
            if (!ShowLid(g_shutting->hatchId, g_shutting->lid.Pose()) || g_shutting->lid.IsClosed()) {
                g_shutting.reset();
            }
        }
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (player && !(g_departure && g_departure->isClimbing)) {
            MakeSolidAgain(*player);
        }
        if (!g_departure) {
            return {};
        }

        const std::uint32_t hatchId = g_departure->hatchId;
        auto* const         hatch = FindLoadedHatch(hatchId);
        if (!player || !player->parentCell || player->parentCell->GetFormID() != g_departure->cellId || !hatch) {
            // Something else has moved the player, who must not be taken through the hatch from there.
            StopClimb();
            (void)ShowLid(hatchId, {});
            g_departure.reset();
            return {};
        }
        if (g_departure->isClimbing && !ServeClimb(*hatch, *FindParts(*hatch), *player)) {
            StartShutting(hatchId, g_departure->hatch.Lid());
            g_departure.reset();
            REX::INFO("[DockedHatch] SHUTTING hatch=0x{:08X}, as the player has let go of its ladder", hatchId);
            return { .shut = hatch };
        }
        const auto step = g_departure->hatch.Advance(passedSec);
        if (step == HatchDeparture::Step::kGiveUp) {
            StartShutting(hatchId, g_departure->hatch.Lid());
            g_departure.reset();
            return {};
        }
        // The game's own clip turns the latch.
        (void)ShowLid(hatchId, { .slideMeters = g_departure->hatch.Lid().Pose().slideMeters });
        return { .goThrough = step == HatchDeparture::Step::kSwitch ? hatch : nullptr };
    }

    void OnPlayerMoved(const RE::PlayerCharacter& player, bool isSeamless)
    {
        DropIfForgotten();
        const auto arrival = std::exchange(g_arrival, {});
        StopClimb();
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
        StopClimb();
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
