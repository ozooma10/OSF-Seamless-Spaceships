// Private Steam 1.16.244 transitionCell companion traversal fix.
// Fixes Bethesda's BSReadWriteLock read-to-write self-deadlock on cell+0x118 when
// TESObjectCELL::ForEachReference (ID 63054) invokes MoveRefAcrossTransition (ID 61382)
// inline from exit visitor 61386 (+0x4E) or entry visitor 61439 (+0x50).
#include <cstddef>
#include <cstdint>
#include <exception>
#include <utility>
#include <vector>

namespace
{
    // Verified Steam 1.16.244.0 / Address Library v21 bindings (see OSF RE world.seamless_transitions_core):
    //   - ID 61385 + 0x76A (0x140A8B76A): call TESObjectCELL::ForEachReference (ID 63054, 0x140B1E190)
    //     on the chamber cell while preparing an exit / door projection.
    //   - ID 61402 + 0x547 (0x140A8F957): call TESObjectCELL::ForEachReference (ID 63054, 0x140B1E190)
    //     on the endpoint cell during close-finish chamber entry.
    //   - ID 61386 + 0x4E  (0x140A8B9BE): call MoveRefAcrossTransition (ID 61382, 0x140A89D60) inline
    //     under the chamber cell read lock.
    //   - ID 61439 + 0x50  (0x140A93D90): call MoveRefAcrossTransition (ID 61382, 0x140A89D60) inline
    //     under the endpoint cell read lock.
    // Those two sites are the only direct callers of ID 61382 in Starfield.exe 1.16.244.0.
    constexpr std::uint64_t kPrepareExitId = 61385;
    constexpr std::ptrdiff_t kPrepareExitForEachOffset = 0x76A;
    constexpr std::uint64_t kCloseEntryId = 61402;
    constexpr std::ptrdiff_t kCloseEntryForEachOffset = 0x547;
    constexpr std::uint64_t kExitVisitorId = 61386;
    constexpr std::ptrdiff_t kExitVisitorMoveOffset = 0x4E;
    constexpr std::uint64_t kEntryVisitorId = 61439;
    constexpr std::ptrdiff_t kEntryVisitorMoveOffset = 0x50;

    static_assert(sizeof(RE::NiMatrix3) == 0x30);

    using MoveFn = void (*)(const RE::NiMatrix3*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESObjectREFR*);

    struct DeferredMove
    {
        RE::NiMatrix3 rot{};
        RE::NiPointer<RE::TESObjectREFR> fromDoor;
        RE::NiPointer<RE::TESObjectREFR> toDoor;
        RE::NiPointer<RE::TESObjectREFR> ref;
        MoveFn invoke{};
        std::uint64_t visitorId{};
        RE::TESFormID fromCellId{};
        RE::TESFormID toCellId{};
    };

    thread_local std::vector<DeferredMove>* g_tlsQueue = nullptr;

    void DrainDeferred(std::vector<DeferredMove>& pending) noexcept
    {
        for (const auto& move : pending) {
            if (!move.ref || move.ref->IsDeleted() ||
                !move.fromDoor || move.fromDoor->IsDeleted() ||
                !move.toDoor || move.toDoor->IsDeleted() ||
                !move.toDoor->parentCell || !move.invoke) {
                REX::WARN("[Companion] Skipped invalidated deferred move visitor={} from={:08X} to={:08X}",
                    move.visitorId, move.fromCellId, move.toCellId);
                continue;
            }
            const auto refId = move.ref->GetFormID();
            const auto base = move.ref->GetBaseObject();
            const auto baseId = base ? base->GetFormID() : 0u;
            const bool isActor = move.ref->Is(RE::FormType::kACHR);
            const auto beforeCell = move.ref->parentCell ? move.ref->parentCell->GetFormID() : 0u;
            try {
                move.invoke(&move.rot, move.fromDoor.get(), move.toDoor.get(), move.ref.get());
            } catch (const std::exception& error) {
                REX::ERROR("[Companion] Deferred move threw ref={:08X} visitor={}: {}",
                    refId, move.visitorId, error.what());
                continue;
            }
            const auto afterCell = move.ref->parentCell ? move.ref->parentCell->GetFormID() : 0u;
            const auto pos = move.ref->GetPosition();
            REX::INFO("[Companion] Transferred ref={:08X} base={:08X} actor={} visitor={} from={:08X} to={:08X} after={:08X} pos=({:.3f},{:.3f},{:.3f})",
                refId, baseId, isActor ? 1 : 0, move.visitorId, beforeCell, move.toCellId, afterCell,
                pos.x, pos.y, pos.z);
        }
    }

    template <std::uint64_t CallerId, std::ptrdiff_t CallOffset>
    struct ForEachScope
    {
        static void Modified(RE::TESObjectCELL* cell, void* visitor, std::uint8_t flags)
        {
            std::vector<DeferredMove> pending;
            auto* previous = std::exchange(g_tlsQueue, &pending);
            {
                const REX::TScopeExit restore([&]() noexcept { g_tlsQueue = previous; });
                Original(cell, visitor, flags);
            }
            if (!pending.empty()) {
                DrainDeferred(pending);
            }
        }

        inline static REL::THook Original{ REL::ID(CallerId), CallOffset, Modified };
    };

    template <std::uint64_t VisitorId, std::ptrdiff_t CallOffset>
    struct DeferMove
    {
        static void Modified(const RE::NiMatrix3* rot, RE::TESObjectREFR* fromDoor,
            RE::TESObjectREFR* toDoor, RE::TESObjectREFR* ref)
        {
            if (g_tlsQueue && rot && fromDoor && toDoor && ref) {
                const auto base = ref->GetBaseObject();
                const auto fromCell = ref->parentCell ? ref->parentCell->GetFormID() : 0u;
                const auto toCell = toDoor->parentCell ? toDoor->parentCell->GetFormID() : 0u;
                g_tlsQueue->push_back(DeferredMove{
                    .rot = *rot,
                    .fromDoor = RE::NiPointer<RE::TESObjectREFR>{ fromDoor },
                    .toDoor = RE::NiPointer<RE::TESObjectREFR>{ toDoor },
                    .ref = RE::NiPointer<RE::TESObjectREFR>{ ref },
                    .invoke = &InvokeOriginal,
                    .visitorId = VisitorId,
                    .fromCellId = fromCell,
                    .toCellId = toCell,
                });
                REX::INFO("[Companion] Deferred ref={:08X} base={:08X} actor={} visitor={} from={:08X} to={:08X}",
                    ref->GetFormID(), base ? base->GetFormID() : 0u, ref->Is(RE::FormType::kACHR) ? 1 : 0,
                    VisitorId, fromCell, toCell);
                return;
            }
            Original(rot, fromDoor, toDoor, ref);
        }

        static void InvokeOriginal(const RE::NiMatrix3* rot, RE::TESObjectREFR* fromDoor,
            RE::TESObjectREFR* toDoor, RE::TESObjectREFR* ref)
        {
            Original(rot, fromDoor, toDoor, ref);
        }

        inline static REL::THook Original{ REL::ID(VisitorId), CallOffset, Modified };
    };

    using ExitScan = ForEachScope<kPrepareExitId, kPrepareExitForEachOffset>;
    using EntryScan = ForEachScope<kCloseEntryId, kCloseEntryForEachOffset>;
    using ExitMove = DeferMove<kExitVisitorId, kExitVisitorMoveOffset>;
    using EntryMove = DeferMove<kEntryVisitorId, kEntryVisitorMoveOffset>;
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    if (sfse->RuntimeVersion() != SFSE::RUNTIME_SF_1_16_244) {
        return false;
    }
    SFSE::Init(sfse, { .trampoline = true });
    if (!ExitScan::Original.GetEnabled() || !EntryScan::Original.GetEnabled() ||
        !ExitMove::Original.GetEnabled() || !EntryMove::Original.GetEnabled()) {
        REX::ERROR("[Companion] Required transitionCell lock-deferral hooks failed to install");
        return false;
    }
    REX::INFO("[Companion] Hooks ready (61385+76A, 61402+547, 61386+4E, 61439+50)");
    return true;
}
