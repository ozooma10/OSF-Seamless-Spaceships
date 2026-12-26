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
                    (base->GetFormID() != 0x144F86 && base->GetFormID() != 0x1721E1)) {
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

    void Observe() noexcept
    {
        Bench::Record({ Bench::Now(), 0, Bench::Kind::kTick });
        auto& request = Bench::g_capture->request;
        if (InterlockedCompareExchange(&request, 2, 1) != 1) {
            return;
        }
        using Queue = RE::BSService::TaskQueue;
        auto* const queue = Queue::GetSingleton();
        if (!queue || !Queue::IsQueueEnabled() || Queue::GetDrainOwnerThreadID() == GetCurrentThreadId()) {
            InterlockedExchange(&request, -1);
            return;
        }
        try {
            queue->AddTask([]() noexcept {
                auto& capture = *Bench::g_capture;
                try {
                    const bool found = Queue::GetDrainOwnerThreadID() == GetCurrentThreadId() && FindBay(capture);
                    InterlockedExchange(&capture.request, found ? 3 : -1);
                } catch (const std::exception& error) {
                    REX::ERROR("[Bench] Bay lookup failed: {}", error.what());
                    InterlockedExchange(&capture.request, -2);
                }
            });
        } catch (const std::bad_alloc&) {
            InterlockedExchange(&request, -2);
        }
    }
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    SFSE::Init(sfse);
    if (!Bench::Start(L"ShipObserver")) {
        return false;
    }
    const auto* tasks = SFSE::GetTaskInterface();
    if (!tasks) {
        return false;
    }
    tasks->AddPermanentTask(Observe);
    return true;
}
