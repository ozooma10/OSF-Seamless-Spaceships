#pragma once

#include <cstdint>
#include <utility>
#include <vector>

// Fixes Starfield's BSReadWriteLock read-to-write self-deadlock on cell + 0x118 during
// native transitionCell crossings: TESObjectCELL::ForEachReference (ID 63054) holds the
// cell read lock while its exit (ID 61386+0x4E) and entry (ID 61439+0x50) visitors call
// MoveRefAcrossTransition (ID 61382), which attempts a write lock on the same cell.
// Deferring each move until the outermost ForEachReference returns lets companions and
// dynamic items cross natively without deadlocking.
namespace OSF::Seamless::TransitionCellRefDeferral
{
    enum class EnqueueResult : std::uint8_t
    {
        kNotActive = 0,
        kEnqueued,
        kDuplicate
    };

    // Thread-local deferral queue shared between ForEachReference scopes and inner move hooks.
    // Nested scopes accumulate into the outermost pending batch so no move runs while an
    // enclosing cell read lock is still held.
    template <class Item>
    class DeferralQueue
    {
    public:
        template <class RunScan, class DrainItem>
        void RunScoped(bool active, RunScan&& runScan, DrainItem&& drainItem)
        {
            if (!active || m_active != nullptr) {
                std::forward<RunScan>(runScan)();
                return;
            }

            std::vector<Item> pending;
            {
                struct ScopeReset
                {
                    std::vector<Item>*& slot;
                    ~ScopeReset() noexcept { slot = nullptr; }
                };

                m_active = &pending;
                const ScopeReset reset{ m_active };
                std::forward<RunScan>(runScan)();
            }

            for (auto& item : pending) {
                if (!drainItem(item)) {
                    break;
                }
            }
        }

        [[nodiscard]] bool IsActive() const noexcept { return m_active != nullptr; }

        template <class KeyOf>
        [[nodiscard]] EnqueueResult TryEnqueue(Item item, KeyOf&& keyOf)
        {
            if (!m_active) {
                return EnqueueResult::kNotActive;
            }
            const auto key = keyOf(item);
            for (const auto& existing : *m_active) {
                if (keyOf(existing) == key) {
                    return EnqueueResult::kDuplicate;
                }
            }
            m_active->push_back(std::move(item));
            return EnqueueResult::kEnqueued;
        }

    private:
        std::vector<Item>* m_active{ nullptr };
    };

#ifndef OSF_SEAMLESS_ENGINE_FREE
    [[nodiscard]] bool AreHooksInstalled();
#endif
}
