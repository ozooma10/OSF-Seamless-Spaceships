#include "ShipTransitionController.h"

namespace
{
    void OnSFSEMessage(SFSE::MessagingInterface::Message* msg)
    {
        if (!msg || msg->type != SFSE::MessagingInterface::kPostPostDataLoad) {
            return;
        }

        auto& ctrl = OSF::Seamless::ShipTransitionController::GetSingleton();
        ctrl.OnDataLoaded();
        if (!ctrl.GetHookStatus().runtimeVersionOk) {
            return;
        }

        if (const auto* tasks = SFSE::GetTaskInterface(); tasks) {
            static bool registeredFrameTask = false;
            if (!registeredFrameTask) {
                registeredFrameTask = true;
                // SFSE permanent tasks execute on job-system worker threads; marshal all engine work
                // onto the game thread via BSService::TaskQueue with all three ownership guards.
                tasks->AddPermanentTask([]() {
                    static std::atomic<bool> pending{ false };

                    auto* queue = RE::BSService::TaskQueue::GetSingleton();
                    if (!queue || !RE::BSService::TaskQueue::IsQueueEnabled()) {
                        return;
                    }
                    if (RE::BSService::TaskQueue::GetDrainOwnerThreadID() == ::GetCurrentThreadId()) {
                        return;
                    }
                    if (pending.exchange(true, std::memory_order_acq_rel)) {
                        return;
                    }
                    queue->AddTask([]() {
                        struct PendingReset
                        {
                            ~PendingReset() noexcept { pending.store(false, std::memory_order_release); }
                        } resetGuard;
                        if (RE::BSService::TaskQueue::GetDrainOwnerThreadID() != ::GetCurrentThreadId()) {
                            return;
                        }
                        OSF::Seamless::ShipTransitionController::GetSingleton().OnFrame();
                    });
                });
                REX::INFO("[OSF Seamless] Registered BSService::TaskQueue main-thread frame pump");
            }
        } else {
            REX::WARN("[OSF Seamless] SFSE TaskInterface unavailable; per-frame polling inactive");
        }
    }
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    SFSE::Init(sfse, { .trampoline = true, .trampolineSize = 1 << 12 });

    const auto runtimeVer = sfse ? sfse->RuntimeVersion() : REL::Version{};
    REX::INFO("=== OSF Seamless Spaceships v{} loading (runtime {}.{}.{}.{}) ===",
        OSF_SEAMLESS_VERSION_STR,
        runtimeVer.major(), runtimeVer.minor(), runtimeVer.patch(), runtimeVer.build());

    OSF::Seamless::ShipTransitionController::GetSingleton().OnPluginLoad(runtimeVer);

    if (const auto* messaging = SFSE::GetMessagingInterface(); messaging) {
        messaging->RegisterListener(OnSFSEMessage);
    }

    return true;
}
