#include "ArrivalWaits.h"

#include "EngineBindings.h"

#include <atomic>
#include <chrono>
#include <optional>
#include <thread>

namespace OSF::Seamless::ArrivalWaits
{
    namespace
    {
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono_literals;

        struct Arrival
        {
            const RE::TESObjectCELL* ship{ nullptr };
            RE::TESWorldSpace*       worldSpace{ nullptr };
            RE::NiPoint3             position{};
            Clock::duration          ownWait{};
            std::uint32_t            gameWaits{ 0 };
        };

        std::optional<Arrival> g_arrival;  // set during a seamless ship transition

        // The ship the player last arrived in this way, until the game moves them again. Only compared, never read.
        std::atomic<const RE::TESObjectCELL*> g_boardedShip{ nullptr };

        // The ship, or the ground outside and what stands on it.
        [[nodiscard]] bool IsArrivalPlaceLoaded()
        {
            return g_arrival->ship ? Engine::IsCellFullyLoaded(g_arrival->ship) :
                                     Engine::AreCellsAroundFullyLoaded(g_arrival->worldSpace, g_arrival->position);
        }

        // The game drops the world's persistent cell, which holds doors, on boarding and loads it again during the exit.
        // Its own wait covers everything else that is loading too, and sleeps for 50 ms at a time.
        [[nodiscard]] bool FinishLoadingOutside(void* loader)
        {
            constexpr auto                             kLongestWait = 250ms;
            static const REL::Relocation<bool(void*)> attachFinishedLoads{ REL::ID(Engine::IDs::AttachFinishedLoads) };

            const auto begin = Clock::now();
            const auto isLoaded = [] {
                return IsArrivalPlaceLoaded() && Engine::IsCellFullyLoaded(g_arrival->worldSpace->GetPersistentCell(false));
            };
            bool loaded = isLoaded();
            while (!loaded && Clock::now() - begin < kLongestWait) {
                attachFinishedLoads(loader);
                loaded = isLoaded();
                if (!loaded) {
                    std::this_thread::sleep_for(1ms);
                }
            }
            g_arrival->ownWait += Clock::now() - begin;
            return loaded;
        }

        // Whether the player can arrive now, so that waiting would only be for things elsewhere.
        template <class IsReady>
        [[nodiscard]] bool CanLeaveOutWait(IsReady isReady)
        {
            if (!g_arrival) {
                return false;
            }
            const bool ready = isReady();
            if (!ready) {
                ++g_arrival->gameWaits;
            }
            return ready;
        }

        // Everything the game is loading. One type per call site, so each keeps the call it replaced.
        template <int Site>
        struct LoadingWait
        {
            static void Modified(void* loader, std::uint32_t priority)
            {
                // A ship that was not loaded ahead only starts loading after the first of these waits.
                if (!CanLeaveOutWait([&] { return g_arrival->worldSpace ? FinishLoadingOutside(loader) : IsArrivalPlaceLoaded(); })) {
                    Original(loader, priority);
                }
            }

            static inline REL::Relocation<void(void*, std::uint32_t)> Original;
        };

        // Path searches already under way. The game also updates them every frame, without waiting. Outdoors it comes to
        // this wait before the persistent cell has loaded, so that cell does not matter here.
        struct PathingWait
        {
            static void Modified(void* pathingManager)
            {
                if (!CanLeaveOutWait(IsArrivalPlaceLoaded)) {
                    Original(pathingManager);
                }
            }

            static inline REL::Relocation<void(void*)> Original;
        };

        // The outdoor cells still being attached. The game attaches a little of them every frame, but finishes them all
        // before it moves the outdoor grid, which includes waiting for each cell's ground behind all the grass nearby.
        // It goes by the player's position, so arriving in a ship looks like a long way too, although indoors the grid
        // stays where it is.
        struct OutdoorAttachWait
        {
            static bool Modified(void* queue, bool finishAll)
            {
                const auto* const inside = RE::TES::GetSingleton()->interiorCell;
                if (finishAll && inside && inside == g_boardedShip) {
                    return true;  // this frame's share was attached just before this call
                }
                return Original(queue, finishAll);
            }

            static inline REL::Relocation<bool(void*, bool)> Original;
        };
    }

    void InstallHooks()
    {
        using namespace Engine::IDs;
        using namespace Engine::Offsets;
        constexpr std::string_view kKept = "transitions keep this wait";
        Engine::HookCall<LoadingWait<0>>(SwitchExteriorGrid, kSwitchExtLoadingWaitCall1, SyncStreamingFlush, kKept);
        Engine::HookCall<LoadingWait<1>>(SwitchExteriorGrid, kSwitchExtLoadingWaitCall2, SyncStreamingFlush, kKept);
        Engine::HookCall<LoadingWait<2>>(MovePlayerToInteriorCell, kMoveIntLoadingWaitCall, SyncStreamingFlush, kKept);
        Engine::HookCall<PathingWait>(MovePlayerToInteriorCell, kMoveIntPathingWaitCall, PathingManagerSyncFlush, kKept);
        Engine::HookCall<OutdoorAttachWait>(TES_UpdateCellQueue, kCellQueueFinishAllCall, CellAttachDetachQueue_Step, kKept);
    }

    Scope::Scope(bool seamlessShip)
    {
        g_boardedShip = nullptr;
        if (!seamlessShip) {
            return;
        }
        g_arrival.emplace();
        if (auto* const setting = Engine::FindNavMeshWaitSetting(); setting && setting->GetBool()) {
            setting->SetBool(false);
            m_navMeshWait = setting;
        }
    }

    Scope::~Scope()
    {
        if (m_navMeshWait) {
            m_navMeshWait->SetBool(true);
        }
        if (g_arrival && (g_arrival->gameWaits != 0 || g_arrival->ownWait >= 1ms)) {
            REX::INFO("[Arrival] The destination was still loading: waited {:.0f} ms for it, and for everything in {} of the game's waits",
                std::chrono::duration<double, std::milli>(g_arrival->ownWait).count(), g_arrival->gameWaits);
        }
        g_arrival.reset();
    }

    void ArriveInside(const RE::TESObjectCELL* ship)
    {
        if (g_arrival) {
            g_arrival->ship = ship;
            g_boardedShip = ship;
        }
    }

    void ArriveOutside(RE::TESWorldSpace* worldSpace, const RE::NiPoint3& position)
    {
        if (g_arrival) {
            g_arrival->worldSpace = worldSpace;
            g_arrival->position = position;
        }
    }
}
