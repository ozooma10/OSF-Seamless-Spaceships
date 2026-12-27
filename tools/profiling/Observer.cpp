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
                Bench::Record({ Bench::Now(), 0, Bench::Kind::kTick });
                auto& capture = *Bench::g_capture;
                const auto request = InterlockedCompareExchange(&capture.request, 2, 1);
                if (request == 4) {
                    ReadCamera(capture);
                    return;
                }
                if (request != 1) {
                    return;
                }
                try {
                    InterlockedExchange(&capture.request, FindBay(capture) ? 3 : -1);
                } catch (const std::exception& error) {
                    REX::ERROR("[Bench] Bay lookup failed: {}", error.what());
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
