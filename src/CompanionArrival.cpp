#include "CompanionArrival.h"

#include "DoorwayMath.h"
#include "EngineBindings.h"

#include <algorithm>
#include <atomic>

namespace OSF::Seamless::CompanionArrival
{
    namespace
    {
        // Where the leader is: position, heading, pitch, cell and, only outdoors, world. Both flags are set for the player.
        // The first one leaves the space between them that the game setting below asks for.
        using PlaceFollowersFn = void(
            RE::Actor*, RE::NiPoint3*, float, float, RE::TESObjectCELL*, RE::TESWorldSpace*, bool, bool);

        std::atomic<bool> g_waiting{ false };
        CompanionEntrance g_entrance;
        double            g_lastFrameMs{ 0.0 };

        bool g_walkingThrough{ false };  // during such a move
        bool g_leftBehind{ false };      // by that move

        [[nodiscard]] Vec3 ToVec3(const RE::NiPoint3& point) noexcept
        {
            return { point.x, point.y, point.z };
        }

        // The game does this in two places, depending on where the player goes. One type per call site, so each keeps the
        // call it replaced.
        template <int Site>
        struct PlaceFollowers
        {
            static void Modified(
                RE::Actor* leader, RE::NiPoint3* position, float yaw, float pitch,
                RE::TESObjectCELL* cell, RE::TESWorldSpace* worldSpace, bool spaced, bool a8)
            {
                if (g_walkingThrough) {
                    g_leftBehind = true;
                    return;
                }
                Original(leader, position, yaw, pitch, cell, worldSpace, spaced, a8);
            }

            static inline REL::Relocation<PlaceFollowersFn*> Original;
        };

        // The game measures along the floor from the player to the spot and beyond. If there is no way it uses the spot itself.
        void BringIn(RE::PlayerCharacter& player)
        {
            constexpr float kUsualMeters = 1.3f;  // from the player to the first companion, with the game's own spacing

            static const REL::Relocation<PlaceFollowersFn*> placeFollowers{ REL::ID(Engine::IDs::PlaceFollowersBehind) };

            g_waiting = false;
            const auto   place = g_entrance.Place(ToVec3(player.GetPosition()));
            RE::NiPoint3 position{ place.position.x, place.position.y, place.position.z };
            auto* const  cell = player.parentCell;
            auto* const  spacing = RE::GameSettingCollection::GetSingleton()->GetSetting("fFollowerSpacingAtDoors");
            const float  usualSpacing = spacing ? spacing->GetFloat() : 0.0f;
            if (spacing) {
                spacing->SetFloat(usualSpacing + (std::max)(place.metersFromPlayer - kUsualMeters, 0.0f));
            }
            placeFollowers(&player, &position, place.yaw, 0.0f, cell, cell->IsInterior() ? nullptr : cell->cellWorldspace, true, true);
            if (spacing) {
                spacing->SetFloat(usualSpacing);
            }
            REX::INFO("[Companions] Coming in at ({:.2f},{:.2f},{:.2f}), {:.1f} m from the player",
                position.x, position.y, position.z, place.metersFromPlayer);
        }

        // Someone to bring companions to, in a place where they can be.
        [[nodiscard]] RE::PlayerCharacter* FindLeader()
        {
            auto* const player = RE::PlayerCharacter::GetSingleton();
            return player && player->parentCell && !player->IsDead() ? player : nullptr;
        }
    }

    void InstallHooks()
    {
        using namespace Engine::IDs;
        using namespace Engine::Offsets;
        constexpr std::string_view kTogether = "companions can arrive on top of the player";
        Engine::HookCall<PlaceFollowers<0>>(MovePlayerToInteriorCell, kMoveIntPlaceFollowersCall, PlaceFollowersBehind, kTogether);
        Engine::HookCall<PlaceFollowers<1>>(PositionPlayer, kPosPlayerPlaceFollowersCall, PlaceFollowersBehind, kTogether);
    }

    Scope::Scope(bool walksThrough)
    {
        g_walkingThrough = walksThrough;
        g_leftBehind = false;
    }

    Scope::~Scope()
    {
        g_walkingThrough = false;
        // Someone who comes straight back is with their companions again.
        const bool waiting = g_leftBehind && !g_waiting;
        if (const auto* const player = RE::PlayerCharacter::GetSingleton(); waiting && player) {
            g_entrance = CompanionEntrance{ ToVec3(player->GetPosition()) };
            g_lastFrameMs = Engine::NowMs();
        }
        g_waiting = waiting;
    }

    bool IsWaiting() noexcept
    {
        return g_waiting;
    }

    void OnFrame(double nowMs)
    {
        constexpr double kLongestFrameMs = 250.0;  // menus and loading do not count

        const double elapsedMs = std::clamp(nowMs - g_lastFrameMs, 0.0, kLongestFrameMs);
        g_lastFrameMs = nowMs;
        auto* const player = FindLeader();
        if (!g_waiting || !player) {
            return;
        }

        Vec3 camera{};
        Vec3 viewDir{};  // stays zero without a camera, so that only the time counts
        const auto  position = ToVec3(player->GetPosition());
        const auto  body = player->Get3D(false);
        const auto* playerCamera = RE::PlayerCamera::GetSingleton();
        if (body && playerCamera && playerCamera->cameraRoot) {
            // Measured from the player's body, so that it does not matter where the scene has its origin.
            const auto& view = playerCamera->cameraRoot->world;
            camera = { position.x + view.translate.x - body->world.translate.x,
                position.y + view.translate.y - body->world.translate.y,
                position.z + view.translate.z - body->world.translate.z };
            viewDir = { view.rotate[1][0], view.rotate[1][1], view.rotate[1][2] };
        }
        if (g_entrance.Advance(elapsedMs, position, camera, viewDir)) {
            BringIn(*player);
        }
    }

    void BringInNow()
    {
        if (auto* const player = FindLeader(); g_waiting && player) {
            BringIn(*player);
        }
    }

    void Forget() noexcept
    {
        g_waiting = false;
    }
}
