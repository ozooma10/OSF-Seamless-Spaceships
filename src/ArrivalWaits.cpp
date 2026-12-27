#include "ArrivalWaits.h"

#include "EngineBindings.h"
#include "ShipPolicy.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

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

        [[nodiscard]] double ToMs(Clock::duration duration)
        {
            return std::chrono::duration<double, std::milli>(duration).count();
        }

        std::optional<Arrival> g_arrival;  // set during a seamless ship transition

        // The ship the player last arrived in this way, until the game moves them again. Only compared, never read.
        std::atomic<const RE::TESObjectCELL*> g_boardedShip{ nullptr };

        // The ship, or the ground outside and what stands on it.
        [[nodiscard]] bool IsArrivalPlaceLoaded()
        {
            return g_arrival->ship ? Engine::IsCellFullyLoaded(g_arrival->ship) :
                                     Engine::AreCellsAroundFullyLoaded(g_arrival->worldSpace, g_arrival->position);
        }

        // Sleeps for about 1 ms. An ordinary sleep of 1 ms takes 2 ms or more.
        class ShortSleep
        {
        public:
            ShortSleep() :
                m_timer(::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE))
            {}

            ~ShortSleep()
            {
                if (m_timer) {
                    ::CloseHandle(m_timer);
                }
            }

            ShortSleep(const ShortSleep&) = delete;
            ShortSleep& operator=(const ShortSleep&) = delete;

            void operator()() const
            {
                constexpr LARGE_INTEGER kFromNow{ .QuadPart = -5000 };  // 0.5 ms in units of 100 ns, which comes out at about 1 ms
                constexpr DWORD         kLimitMs = 10;

                if (!m_timer || !::SetWaitableTimerEx(m_timer, &kFromNow, 0, nullptr, nullptr, nullptr, 0) ||
                    ::WaitForSingleObject(m_timer, kLimitMs) != WAIT_OBJECT_0) {
                    std::this_thread::sleep_for(1ms);
                }
            }

        private:
            HANDLE m_timer;
        };

        // The game's own wait covers everything it is loading anywhere, and sleeps for 50 ms at a time.
        [[nodiscard]] bool FinishLoadingOutside(void* loader)
        {
            static const REL::Relocation<bool(void*)> attachFinishedLoads{ REL::ID(Engine::IDs::AttachFinishedLoads) };

            const auto begin = Clock::now() - g_arrival->ownWait;  // one limit for all waits of an exit
            const auto evaluate = [begin] {
#ifdef OSF_SHIP_PROFILE
                const Bench::Scope readyTime{ Bench::Kind::kExitReady };
#endif
                const auto* const worldCell = g_arrival->worldSpace->GetPersistentCell(false);
                return EvaluateExitWait(IsArrivalPlaceLoaded(), worldCell && worldCell->IsAttached(), ToMs(Clock::now() - begin));
            };
            const ShortSleep shortSleep;
            auto             action = evaluate();
            while (action == ExitWaitAction::kWait) {
                {
#ifdef OSF_SHIP_PROFILE
                    const Bench::Scope attachTime{ Bench::Kind::kAttachLoads };
#endif
                    attachFinishedLoads(loader);
                }
                action = evaluate();
                if (action == ExitWaitAction::kWait) {
#ifdef OSF_SHIP_PROFILE
                    const Bench::Scope sleepTime{ Bench::Kind::kExitSleep };
#endif
                    shortSleep();
                }
            }
            g_arrival->ownWait = Clock::now() - begin;
            return action == ExitWaitAction::kArrive;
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
        template <std::uint64_t Caller, std::ptrdiff_t Offset>
        struct LoadingWait
        {
            static void Modified(void* loader, std::uint32_t priority)
            {
#ifdef OSF_SHIP_PROFILE
                if constexpr (Caller == Engine::IDs::MovePlayerToInteriorCell) {
                    Bench::EndPart(Bench::Kind::kMoveToLoads);
                }
#endif
                // A ship that was not loaded ahead only starts loading after the first of these waits.
                if (!CanLeaveOutWait([&] { return g_arrival->worldSpace ? FinishLoadingOutside(loader) : IsArrivalPlaceLoaded(); })) {
#ifdef OSF_SHIP_PROFILE
                    const Bench::Scope waitTime{ Bench::Kind::kGameWait };
#endif
                    Original(loader, priority);
                }
            }

            static inline REL::THook Original{ REL::ID(Caller), Offset, Modified };
        };

        // Path searches already under way. The game also updates them every frame, without waiting.
        struct PathingWait
        {
            static void Modified(void* pathingManager)
            {
#ifdef OSF_SHIP_PROFILE
                Bench::EndPart(Bench::Kind::kMoveToPaths);
#endif
                if (!CanLeaveOutWait(IsArrivalPlaceLoaded)) {
                    Original(pathingManager);
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MovePlayerToInteriorCell), Engine::Offsets::kMoveIntPathingWaitCall, Modified };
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
#ifdef OSF_SHIP_PROFILE
                const Bench::Scope queueTime{ Bench::Kind::kCellQueue };
#endif
                return Original(queue, finishAll);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::TES_UpdateCellQueue), Engine::Offsets::kCellQueueFinishAllCall, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        using namespace Engine::IDs;
        using namespace Engine::Offsets;
        return Engine::AreInstalled<
            LoadingWait<SwitchExteriorGrid, kSwitchExtLoadingWaitCall1>, LoadingWait<SwitchExteriorGrid, kSwitchExtLoadingWaitCall2>,
            LoadingWait<MovePlayerToInteriorCell, kMoveIntLoadingWaitCall>, PathingWait, OutdoorAttachWait>();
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
            REX::DEBUG("[Arrival] The destination was still loading: waited {:.0f} ms for it, and for everything in {} of the game's waits",
                ToMs(g_arrival->ownWait), g_arrival->gameWaits);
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

    void Forget() noexcept
    {
        g_boardedShip = nullptr;
    }
}
