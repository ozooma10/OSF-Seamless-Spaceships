#include "ShipTransitionController.h"
#ifdef OSF_SEAMLESS_AIRLOCK_PROOF
#    include "AirlockProof.h"
#endif
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

namespace
{
    // The details of every door are only for whoever works on the mod, and the test scripts read them.
#ifdef OSF_SEAMLESS_RELEASE
    constexpr auto kLogLevel = REX::ELogLevel::Info;
#else
    constexpr auto kLogLevel = REX::ELogLevel::Debug;
#endif

    void PumpFrame()
    {
        static std::atomic<bool> pending{ false };

        auto* const queue = RE::BSService::TaskQueue::GetSingleton();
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
            if (RE::BSService::TaskQueue::GetDrainOwnerThreadID() == ::GetCurrentThreadId()) {
                OSF::Seamless::ShipTransitionController::GetSingleton().OnFrame();
#ifdef OSF_SEAMLESS_AIRLOCK_PROOF
                OSF::Seamless::AirlockProof::OnFrame();
#endif
            }
            // Last, so that no second task can be queued while OnFrame still runs.
            pending.store(false, std::memory_order_release);
        });
    }

    void OnSFSEMessage(SFSE::MessagingInterface::Message* msg)
    {
        if (!msg || msg->type != SFSE::MessagingInterface::kPostPostDataLoad) {
            return;
        }

        static bool started = false;
        if (std::exchange(started, true)) {
            return;
        }

        OSF::Seamless::ShipTransitionController::GetSingleton().OnDataLoaded();

        const auto* const tasks = SFSE::GetTaskInterface();
        if (!tasks) {
            REX::WARN("[OSF Seamless] SFSE TaskInterface unavailable; per-frame polling inactive");
            return;
        }
        tasks->AddPermanentTask(PumpFrame);
        REX::DEBUG("[OSF Seamless] Registered BSService::TaskQueue main-thread frame pump");
    }
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    // This also puts in the hooks. Each one is a static that has registered itself by now.
    SFSE::Init(sfse, { .logLevel = kLogLevel, .logName = "Seamless Spaceships", .trampoline = true });
#ifdef OSF_SHIP_PROFILE
    if (!Bench::Start(L"ShipProfile")) {
        REX::ERROR("[Bench] Cannot create timing buffer");
    }
#endif

    REX::INFO("=== OSF Seamless Spaceships v{} loading ===", OSF_SEAMLESS_VERSION_STR);

    if (!OSF::Seamless::ShipTransitionController::GetSingleton().OnPluginLoad()) {
        return true;
    }

    if (const auto* messaging = SFSE::GetMessagingInterface()) {
        messaging->RegisterListener(OnSFSEMessage);
    }

    return true;
}
