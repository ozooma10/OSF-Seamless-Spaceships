#include "EngineBindings.h"
#include "Trace.h"

namespace
{
    using namespace OSF::Seamless;

    // Requested once during setup, outside the measurement windows. Resolve the
    // generated door pair from the current home ship even with the mod absent.
    bool FindBay(Bench::Capture& result)
    {
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->parentCell || player->parentCell->IsInterior()) {
            return false;
        }
        const auto home = Engine::GetPlayerHomeShipSafe(player);
        if (!home || home->IsDisabled() || !home->Get3D(false)) {
            return false;
        }
        for (auto* cell : Engine::CollectLandedShipCells(home.get(), player->parentCell->cellWorldspace, player->parentCell)) {
            bool found = false;
            cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                using enum RE::BSContainer::ForEachResult;
                if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
                    return kContinue;
                }
                const auto base = ref->GetBaseObject();
                if (!base || !base->Is(RE::FormType::kDOOR) ||
                    (base->GetFormID() != 0x144F86 && base->GetFormID() != 0x1721E1 && base->GetFormID() != 0x16C025)) {
                    return kContinue;
                }
                Engine::DoorInfo info;
                if (!Engine::InspectDoor(ref.get(), info) || Engine::GetShipOfCell(info.destCell).get() != home.get()) {
                    return kContinue;
                }
                const auto linked = Engine::ResolveLinkedDoor(info.linkedDoorHandle);
                if (!linked) {
                    return kContinue;
                }
                result.ship = home->GetFormID();
                result.base = info.baseFormId;
                result.templateId = home->GetBaseObject() ? home->GetBaseObject()->GetFormID() : 0;
                result.outside = info.doorFormId;
                result.inside = linked->GetFormID();
                result.cell = info.destCellFormId;
                result.x = info.doorPos.x;
                result.y = info.doorPos.y;
                result.z = info.doorPos.z;
                result.yaw = info.doorRot.z;
                found = true;
                return kStop;
            });
            if (found) {
                return true;
            }
        }
        return false;
    }

    // A generated seat has a different reference in every run. The host has
    // already saved the bay coordinates when it requests the seat's position.
    bool FindSeat(Bench::Capture& result)
    {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->parentCell : nullptr;
        auto* const pilotSeat = RE::TESForm::LookupByID<RE::BGSKeyword>(0x5627);  // SpaceshipCockpitPilotSeat
        if (!cell || cell->GetFormID() != result.cell || !pilotSeat) {
            return false;
        }
        result.seat = 0;
        cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
            using enum RE::BSContainer::ForEachResult;
            const auto base = ref ? ref->GetBaseObject() : nullptr;
            if (!base || !base->Is(RE::FormType::kFURN) || ref->IsDisabled() || ref->IsDeleted() || !ref->HasKeyword(pilotSeat)) {
                return kContinue;
            }
            const auto pos = ref->GetPosition();
            result.seat = ref->GetFormID();
            result.x = pos.x;
            result.y = pos.y;
            result.z = pos.z;
            result.yaw = ref->GetAngleZ();
            return kStop;
        });
        return result.seat != 0;
    }

    // A permanent task runs several times per frame. Coalesce as in the
    // plugin and timestamp only work actually executed in the game drain.
    std::atomic<bool> g_pending{ false };
    using Queue = RE::BSService::TaskQueue;

    // Sample only on request. The host never gets engine pointers.
    void ReadCamera(Bench::Capture& capture)
    {
        const auto* camera = RE::PlayerCamera::GetSingleton();
        if (!camera || !camera->currentState) {
            InterlockedExchange(&capture.request, -1);
            return;
        }
        const auto index = [camera](const void* state) {
            for (std::uint32_t i = 0; i < RE::CameraState::kTotal; ++i) {
                if (camera->cameraStates[i] == state) {
                    return i;
                }
            }
            return static_cast<std::uint32_t>(RE::CameraState::kTotal);
        };
        const auto stack = camera->stateStack.GetStates();
        capture.camera = index(camera->currentState);
        capture.stackDepth = static_cast<std::uint32_t>(stack.size());
        capture.stackTop = stack.empty() ? RE::CameraState::kTotal : index(stack.back());
        InterlockedExchange(&capture.request, 5);
    }

    // During a stationary bay comparison the tick's otherwise unused duration
    // holds the observed state. Never infer an unload from a missing cell.
    std::uint32_t ReadBayState(const Bench::Capture& capture)
    {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* camera = RE::PlayerCamera::GetSingleton();
        const auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(capture.cell);
        auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.outside);
        if (!player || !player->parentCell || player->parentCell->IsInterior() || !cell || !door ||
            !camera || !camera->IsInFirstPerson()) {
            return 0;
        }
        const auto pos = player->GetPosition();
        static const auto origin = pos;
        static const auto yaw = player->GetAngleZ();
        static const auto pitch = player->GetAngleX();
        if (pos.GetDistance(origin) > 0.05f || std::abs(WrapAnglePi(player->GetAngleZ() - yaw)) > 0.01f ||
            std::abs(player->GetAngleX() - pitch) > 0.01f) {
            return 0;
        }
        const auto state = Engine::GetDoorOpenState(door);
        const bool mounted = Engine::CellHasMountedSubScene(cell);
        if (state == DoorOpenState::kOpen && mounted) {
            return 1;
        }
        return state == DoorOpenState::kClosed ? (mounted ? 2 : 3) : 0;
    }

    void Observe() noexcept
    {
        auto* const queue = Queue::GetSingleton();
        if (!queue || !Queue::IsQueueEnabled() || Queue::GetDrainOwnerThreadID() == GetCurrentThreadId() ||
            g_pending.exchange(true)) {
            return;
        }
        try {
            queue->AddTask([]() noexcept {
                struct Reset
                {
                    ~Reset() { g_pending = false; }
                } reset;
                if (Queue::GetDrainOwnerThreadID() != GetCurrentThreadId()) {
                    return;
                }
                const auto now = Bench::Now();
                auto& capture = *Bench::g_capture;
                const auto request = InterlockedCompareExchange(&capture.request, 2, 1);
                const auto state = request == 10 ? ReadBayState(capture) : 0u;
                Bench::Record({ now, state, Bench::Kind::kTick });
                if (request == 10) {
                    std::atomic_ref(capture.camera).store(state);
                    return;
                }
                if (request == 4) {
                    ReadCamera(capture);
                    return;
                }
                // While the hatch opens, remember whether a traversal actually began.
                if (request == 8) {
                    const auto* player = RE::PlayerCharacter::GetSingleton();
                    if (player && player->unk10A8 != 0u) {
                        InterlockedCompareExchange(&capture.request, 9, 8);
                    }
                    return;
                }
                if (request != 1 && request != 6) {
                    return;
                }
                try {
                    const auto status = request == 1 ? (FindBay(capture) ? 3 : -1) : (FindSeat(capture) ? 7 : -1);
                    InterlockedExchange(&capture.request, status);
                } catch (const std::exception& error) {
                    REX::ERROR("[Bench] Ship lookup failed: {}", error.what());
                    InterlockedExchange(&capture.request, -2);
                }
            });
        } catch (const std::bad_alloc&) {
            InterlockedExchange(&Bench::g_capture->request, -2);
            g_pending = false;
        }
    }
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    SFSE::Init(sfse);
    if (!Bench::Start(L"ShipObserver")) {
        return false;
    }
    const auto* messaging = SFSE::GetMessagingInterface();
    return messaging && messaging->RegisterListener([](SFSE::MessagingInterface::Message* message) {
        if (message && message->type == SFSE::MessagingInterface::kPostPostDataLoad) {
            if (const auto* tasks = SFSE::GetTaskInterface()) {
                tasks->AddPermanentTask(Observe);
            }
        }
    });
}
