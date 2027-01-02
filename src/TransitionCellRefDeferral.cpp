#include "TransitionCellRefDeferral.h"

#include "Config.h"
#include "EngineBindings.h"

#include <cstdint>
#include <exception>
#include <utility>

namespace OSF::Seamless::TransitionCellRefDeferral
{
    namespace
    {
        static_assert(sizeof(RE::NiMatrix3) == 0x30);

        using MoveFn = void (*)(const RE::NiMatrix3*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESObjectREFR*);

        struct DeferredMove
        {
            RE::NiMatrix3                    rot{};
            RE::NiPointer<RE::TESObjectREFR> fromDoor;
            RE::NiPointer<RE::TESObjectREFR> toDoor;
            RE::NiPointer<RE::TESObjectREFR> ref;
            MoveFn                           invoke{ nullptr };
            std::uint64_t                    visitorId{ 0u };
            RE::TESFormID                    fromCellId{ 0u };
            RE::TESFormID                    toCellId{ 0u };
        };

        thread_local DeferralQueue<DeferredMove> g_tlsQueue{};

        [[nodiscard]] bool ShouldDeferNow() noexcept
        {
            const auto cfg = ConfigManager::GetSingleton().Get();
            return IsDockedAirlockEnabled(cfg.enabled, cfg.ship);
        }

        // Returns false to stop draining immediately when the world is tearing down.
        [[nodiscard]] bool ExecuteDeferredMove(const DeferredMove& move) noexcept
        {
            if (Engine::IsWorldGoingAway()) {
                REX::WARN("[DockedAirlock] Aborted deferred transitionCell ref moves during world teardown");
                return false;
            }
            if (!move.ref || move.ref->IsDeleted() ||
                !move.fromDoor || move.fromDoor->IsDeleted() ||
                !move.toDoor || move.toDoor->IsDeleted() ||
                !move.ref->parentCell || !move.toDoor->parentCell || !move.invoke) {
                REX::WARN("[DockedAirlock] Skipped invalidated deferred ref move visitor={} from={:08X} to={:08X}",
                    move.visitorId, move.fromCellId, move.toCellId);
                return true;
            }
            if (move.ref->parentCell == move.toDoor->parentCell) {
                return true;
            }

            const auto        refId = move.ref->GetFormID();
            const auto        base = move.ref->GetBaseObject();
            const auto        baseId = base ? base->GetFormID() : 0u;
            const bool        isActor = move.ref->Is(RE::FormType::kACHR);
            const auto        beforeCell = move.ref->parentCell->GetFormID();

            try {
                move.invoke(&move.rot, move.fromDoor.get(), move.toDoor.get(), move.ref.get());
            } catch (const std::exception& error) {
                REX::ERROR("[DockedAirlock] Deferred transitionCell move threw ref={:08X} visitor={}: {}",
                    refId, move.visitorId, error.what());
                return true;
            }

            const auto afterCell = move.ref->parentCell ? move.ref->parentCell->GetFormID() : 0u;
            const auto pos = move.ref->GetPosition();
            REX::DEBUG("[DockedAirlock] Transferred ref={:08X} base={:08X} actor={} visitor={} from={:08X} to={:08X} after={:08X} pos=({:.3f},{:.3f},{:.3f})",
                refId, baseId, isActor ? 1 : 0, move.visitorId, beforeCell, move.toCellId, afterCell,
                pos.x, pos.y, pos.z);
            return true;
        }

        template <std::uint64_t CallerId, std::ptrdiff_t CallOffset>
        struct ForEachScope
        {
            static void Modified(RE::TESObjectCELL* cell, void* visitor, std::uint8_t flags)
            {
                g_tlsQueue.RunScoped(
                    ShouldDeferNow(),
                    [&]() { Original(cell, visitor, flags); },
                    ExecuteDeferredMove);
            }

            inline static REL::THook Original{ REL::ID(CallerId), CallOffset, Modified };
        };

        template <std::uint64_t VisitorId, std::ptrdiff_t CallOffset>
        struct DeferMove
        {
            static void Modified(
                const RE::NiMatrix3* rot,
                RE::TESObjectREFR*   fromDoor,
                RE::TESObjectREFR*   toDoor,
                RE::TESObjectREFR*   ref)
            {
                if (g_tlsQueue.IsActive() && rot && fromDoor && toDoor && ref) {
                    const auto base = ref->GetBaseObject();
                    const auto fromCell = ref->parentCell ? ref->parentCell->GetFormID() : 0u;
                    const auto        toCell = toDoor->parentCell ? toDoor->parentCell->GetFormID() : 0u;
                    const auto        refId = ref->GetFormID();
                    const auto        baseId = base ? base->GetFormID() : 0u;
                    const bool        isActor = ref->Is(RE::FormType::kACHR);

                    const auto result = g_tlsQueue.TryEnqueue(
                        DeferredMove{
                            .rot = *rot,
                            .fromDoor = RE::NiPointer<RE::TESObjectREFR>{ fromDoor },
                            .toDoor = RE::NiPointer<RE::TESObjectREFR>{ toDoor },
                            .ref = RE::NiPointer<RE::TESObjectREFR>{ ref },
                            .invoke = &InvokeOriginal,
                            .visitorId = VisitorId,
                            .fromCellId = fromCell,
                            .toCellId = toCell,
                        },
                        [](const DeferredMove& move) noexcept { return move.ref.get(); });

                    if (result == EnqueueResult::kEnqueued) {
                        REX::DEBUG("[DockedAirlock] Deferred ref={:08X} base={:08X} actor={} visitor={} from={:08X} to={:08X}",
                            refId, baseId, isActor ? 1 : 0, VisitorId, fromCell, toCell);
                        return;
                    }
                    if (result == EnqueueResult::kDuplicate) {
                        return;
                    }
                }
                Original(rot, fromDoor, toDoor, ref);
            }

            static void InvokeOriginal(
                const RE::NiMatrix3* rot,
                RE::TESObjectREFR*   fromDoor,
                RE::TESObjectREFR*   toDoor,
                RE::TESObjectREFR*   ref)
            {
                Original(rot, fromDoor, toDoor, ref);
            }

            inline static REL::THook Original{ REL::ID(VisitorId), CallOffset, Modified };
        };

        using ExitScan = ForEachScope<Engine::IDs::TransitionCell_PrepareExit, Engine::Offsets::kTransitionExitForEachCall>;
        using EntryScan = ForEachScope<Engine::IDs::DoorHandleClose, Engine::Offsets::kTransitionEntryForEachCall>;
        using ExitMove = DeferMove<Engine::IDs::TransitionCell_ExitVisitor, Engine::Offsets::kTransitionExitMoveRefCall>;
        using EntryMove = DeferMove<Engine::IDs::TransitionCell_EntryVisitor, Engine::Offsets::kTransitionEntryMoveRefCall>;
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<ExitScan, EntryScan, ExitMove, EntryMove>();
    }
}
