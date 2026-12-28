#include "ArrivalWaits.h"

#include "EngineBindings.h"
#include "ShipPolicy.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

#include <atomic>
#include <chrono>
#include <format>
#include <optional>
#include <string_view>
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
            Clock::time_point        begin{ Clock::now() };
            std::string_view         stateAtFirst{ "unknown" };
            Clock::duration          ownWait{};      // for the place itself
            Clock::duration          loadingWait{};  // the game's, for everything it is loading anywhere
            Clock::duration          pathingWait{};  // the game's, for every path search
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

        [[nodiscard]] std::string_view DescribeArrivalPlace()
        {
            if (IsArrivalPlaceLoaded()) {
                return "loaded";
            }
            return g_arrival->ship && !Engine::CellHasMountedSubScene(g_arrival->ship) ? "not loaded ahead" : "still loading";
        }

        // Adds the time until the end of the scope to one of the waits of a seamless transition.
        class WaitTimer
        {
        public:
            explicit WaitTimer(Clock::duration Arrival::* wait) :
                m_wait(wait)
            {}

            ~WaitTimer()
            {
                if (g_arrival) {
                    (*g_arrival).*m_wait += Clock::now() - m_begin;
                }
            }

            WaitTimer(const WaitTimer&) = delete;
            WaitTimer& operator=(const WaitTimer&) = delete;

        private:
            Clock::duration Arrival::* m_wait;
            Clock::time_point          m_begin{ Clock::now() };
        };

        void LogWaits(const Arrival& arrival)
        {
            const double totalMs = ToMs(Clock::now() - arrival.begin);
            const bool   isSlow = totalMs >= kSlowTransitionMs;
            if (!isSlow && arrival.ownWait + arrival.loadingWait + arrival.pathingWait < 1ms) {
                return;
            }
            const auto text = std::format(
                "[Arrival] Moving the player {} took {:.0f} ms. State at first: {}. Waited {:.0f} ms for that place, {:.0f} ms for everything the game was loading and {:.0f} ms for path searches. Free memory: {} MB",
                arrival.ship ? "inside" : "outside", totalMs, arrival.stateAtFirst, ToMs(arrival.ownWait),
                ToMs(arrival.loadingWait), ToMs(arrival.pathingWait), Engine::QueryAvailablePhysicalMemoryMB());
            if (isSlow) {
                REX::WARN("{}", text);
            } else {
                REX::DEBUG("{}", text);
            }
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

        // Everything the game is loading. Left out when the player can arrive now, so that waiting would only be for things
        // elsewhere. One type per call site, so each keeps the call it replaced.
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
                if (!g_arrival || !(g_arrival->worldSpace ? FinishLoadingOutside(loader) : IsArrivalPlaceLoaded())) {
#ifdef OSF_SHIP_PROFILE
                    const Bench::Scope waitTime{ Bench::Kind::kGameWait };
#endif
                    const WaitTimer timer{ &Arrival::loadingWait };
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
                if (!g_arrival || !IsArrivalPlaceLoaded()) {
                    const WaitTimer timer{ &Arrival::pathingWait };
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
        if (g_arrival) {
            LogWaits(*g_arrival);
        }
        g_arrival.reset();
    }

    void ArriveInside(const RE::TESObjectCELL* ship)
    {
        if (g_arrival) {
            g_arrival->ship = ship;
            g_arrival->stateAtFirst = DescribeArrivalPlace();
            g_boardedShip = ship;
        }
    }

    void ArriveOutside(RE::TESWorldSpace* worldSpace, const RE::NiPoint3& position)
    {
        if (g_arrival) {
            g_arrival->worldSpace = worldSpace;
            g_arrival->position = position;
            g_arrival->stateAtFirst = DescribeArrivalPlace();
        }
    }

    void Forget() noexcept
    {
        g_boardedShip = nullptr;
    }
}
