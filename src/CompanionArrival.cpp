#include "CompanionArrival.h"

#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <algorithm>
#include <atomic>
#include <utility>
#include <vector>

namespace OSF::Seamless::CompanionArrival
{
    namespace
    {
        // Where the leader is: position, heading, pitch, cell and, only outdoors, world. Both flags are set for the player.
        // The first one leaves the space between them that the game setting below asks for.
        using PlaceFollowersFn = void(
            RE::Actor*, RE::NiPoint3*, float, float, RE::TESObjectCELL*, RE::TESWorldSpace*, bool, bool);

        enum class Moment
        {
            kOther,
            kWalkingThrough,
            kBringingIn
        };

        struct LeftBehind
        {
            RE::TESFormID id{ 0 };
            FollowerPlace place;
        };

        std::atomic<bool> g_waiting{ false };
        CompanionEntrance g_entrance;
        double            g_lastFrameMs{ 0.0 };

        Moment                  g_moment{ Moment::kOther };
        std::vector<LeftBehind> g_leftBehind;

        [[nodiscard]] FollowerPlace FindPlace(const RE::Actor& follower, const RE::PlayerCharacter& player)
        {
            const auto* const cell = follower.parentCell;
            const auto* const playerCell = player.parentCell;
            const bool        isTogether = cell && playerCell &&
                                    (cell == playerCell || (!cell->IsInterior() && !playerCell->IsInterior() && cell->cellWorldspace == playerCell->cellWorldspace));
            return { .isAcross = !isTogether, .metersFromPlayer = follower.GetPosition().GetDistance(player.GetPosition()) };
        }

        // The game asks this before it puts everyone who follows the leader behind them.
        struct CollectFollowers
        {
            static bool Modified(RE::Actor* leader, RE::BSScrapArray<RE::NiPointer<RE::Actor>>& followers)
            {
                const auto* const player = RE::PlayerCharacter::GetSingleton();
                if (g_moment == Moment::kOther || !player || leader != player) {
                    return Original(leader, followers);
                }

                if (g_moment == Moment::kWalkingThrough) {
                    (void)Original(leader, followers);
                    for (const auto& follower : followers) {
                        if (const auto place = FindPlace(*follower, *player); IsLeftBehind(place)) {
                            g_leftBehind.push_back({ .id = follower->GetFormID(), .place = place });
                        }
                    }
                    followers.clear();
                    return false;
                }

                for (const auto& [id, place] : std::exchange(g_leftBehind, {})) {
                    auto* const follower = RE::TESForm::LookupByID<RE::Actor>(id);
                    if (follower && HasStillToCome(place, FindPlace(*follower, *player))) {
                        followers.push_back(RE::NiPointer<RE::Actor>{ follower });
                    }
                }
                return !followers.empty();
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::PlaceFollowersBehind), Engine::Offsets::kPlaceFollowersCollectCall, Modified };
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
            g_moment = Moment::kBringingIn;
            placeFollowers(&player, &position, place.yaw, 0.0f, cell, cell->IsInterior() ? nullptr : cell->cellWorldspace, true, true);
            g_moment = Moment::kOther;
            if (spacing) {
                spacing->SetFloat(usualSpacing);
            }
            REX::DEBUG("[Companions] Coming in at ({:.2f},{:.2f},{:.2f}), {:.1f} m from the player",
                position.x, position.y, position.z, place.metersFromPlayer);
        }

        // Someone to bring companions to, in a place where they can be.
        [[nodiscard]] RE::PlayerCharacter* FindLeader()
        {
            auto* const player = RE::PlayerCharacter::GetSingleton();
            return player && player->parentCell && !player->IsDead() ? player : nullptr;
        }
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<CollectFollowers>();
    }

    Scope::Scope(bool walksThrough, const std::optional<CompanionEntrance>& entrance) :
        m_entrance(entrance)
    {
        g_moment = walksThrough ? Moment::kWalkingThrough : Moment::kOther;
        g_leftBehind.clear();
    }

    Scope::~Scope()
    {
        g_moment = Moment::kOther;
        // Nobody who was still on their way when the player turned back is left behind now.
        const auto* const player = RE::PlayerCharacter::GetSingleton();
        const bool        waiting = player && !g_leftBehind.empty();
        if (waiting) {
            g_entrance = m_entrance.value_or(CompanionEntrance{ ToVec3(player->GetPosition()) });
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
