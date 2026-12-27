#include "VisualSnap.h"

#include "EngineBindings.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

#include <algorithm>
#include <cstring>

namespace OSF::Seamless
{
    namespace
    {
        namespace VisualSnapIDs
        {
            inline constexpr std::uint64_t SceneDB_Global = 837401;                   // RVA 0x5975168
            inline constexpr std::uint64_t StreamlineApplyPreExposure = 934923;       // RVA 0x5FAB188 (uint8_t)
            inline constexpr std::uint64_t StaticShadowMapRenderCount = 933705;       // RVA 0x5FA10A0 (uint32_t)
            inline constexpr std::uint64_t DynamicShadowFadeSeconds = 935050;         // RVA 0x5FAB6C8 (float)
            inline constexpr std::uint64_t DiffuseProbeFastConvergeCount = 930964;    // RVA 0x5F8E718 (uint32_t)
        }

        template <class T>
        [[nodiscard]] T& GameValue(std::uint64_t id)
        {
            return *reinterpret_cast<T*>(REL::ID(id).address());
        }

#ifdef OSF_SHIP_PROFILE
        std::int64_t g_boostStart = 0;  // set while shadows and indirect light are raised
#endif
    }

    VisualSnap& VisualSnap::GetSingleton()
    {
        static VisualSnap instance;
        return instance;
    }

    bool VisualSnap::WriteMainSceneInitHistoryFlag() noexcept
    {
        const std::uint32_t sceneIdx = Engine::GetMainWorldSceneId();
        if (sceneIdx == 0xFFFFFFu || sceneIdx >= 64u) {
            return false;
        }

        const auto sceneDb = GameValue<std::uintptr_t>(VisualSnapIDs::SceneDB_Global);
        if (sceneDb == 0u || !Engine::ProbeReadable(sceneDb + 0x130u, sizeof(std::uintptr_t))) {
            return false;
        }

        std::uintptr_t hostTable = 0u;
        std::memcpy(&hostTable, reinterpret_cast<const void*>(sceneDb + 0x130u), sizeof(hostTable));
        if (hostTable == 0u || !Engine::ProbeReadable(hostTable + 0x38u, sizeof(std::uintptr_t))) {
            return false;
        }

        std::uintptr_t lumCol = 0u;
        std::memcpy(&lumCol, reinterpret_cast<const void*>(hostTable + 0x38u), sizeof(lumCol));
        if (lumCol == 0u || !Engine::ProbeReadable(lumCol + 0x08u, sizeof(std::uintptr_t))) {
            return false;
        }

        std::uintptr_t dataPtr = 0u;
        std::memcpy(&dataPtr, reinterpret_cast<const void*>(lumCol + 0x08u), sizeof(dataPtr));
        const std::uintptr_t entryAddr = dataPtr + static_cast<std::uintptr_t>(sceneIdx) * 0x18u;
        if (dataPtr == 0u || !Engine::ProbeReadable(entryAddr, 0x18u)) {
            return false;
        }

        *reinterpret_cast<std::uint8_t*>(entryAddr + 0x10u) = 1u;
        return true;
    }

    void VisualSnap::ApplyCaptureAndOverridesLocked(bool restartExposure) noexcept
    {
        if (restartExposure) {
            auto& preExposure = GameValue<std::uint8_t>(VisualSnapIDs::StreamlineApplyPreExposure);
            if (!m_tracker.preExposureOverridden) {
                m_tracker.savedPreExposure = preExposure;
            }
            if (m_tracker.savedPreExposure != 0u) {
                preExposure = 0u;
                m_tracker.preExposureOverridden = true;
            }
        }

        auto& staticShadowCount = GameValue<std::uint32_t>(VisualSnapIDs::StaticShadowMapRenderCount);
        auto& shadowFadeSeconds = GameValue<float>(VisualSnapIDs::DynamicShadowFadeSeconds);
        auto& giConvergeCount = GameValue<std::uint32_t>(VisualSnapIDs::DiffuseProbeFastConvergeCount);
        if (!m_tracker.shadowGiOverridden) {
            m_tracker.savedStaticShadowCount = staticShadowCount;
            m_tracker.savedDynShadowFadeSec = shadowFadeSeconds;
            m_tracker.savedGiConvergeCount = giConvergeCount;
            m_tracker.shadowGiOverridden = true;
#ifdef OSF_SHIP_PROFILE
            g_boostStart = Bench::Now();
#endif
        }
        staticShadowCount = (std::max)(m_tracker.savedStaticShadowCount, VisualSnapTracker::kBoostStaticShadowCount);
        shadowFadeSeconds = VisualSnapTracker::kBoostDynShadowFadeSec;
        giConvergeCount = (std::max)(m_tracker.savedGiConvergeCount, VisualSnapTracker::kBoostGiConvergeCount);
    }

    void VisualSnap::ApplyRestoresLocked(bool restorePreExposure, bool restoreShadowGi) noexcept
    {
        if (restorePreExposure) {
            GameValue<std::uint8_t>(VisualSnapIDs::StreamlineApplyPreExposure) = m_tracker.savedPreExposure;
        }
        if (restoreShadowGi) {
            GameValue<std::uint32_t>(VisualSnapIDs::StaticShadowMapRenderCount) = m_tracker.savedStaticShadowCount;
            GameValue<float>(VisualSnapIDs::DynamicShadowFadeSeconds) = m_tracker.savedDynShadowFadeSec;
            GameValue<std::uint32_t>(VisualSnapIDs::DiffuseProbeFastConvergeCount) = m_tracker.savedGiConvergeCount;
#ifdef OSF_SHIP_PROFILE
            Bench::Record({ g_boostStart, static_cast<std::uint32_t>(Bench::Now() - g_boostStart), Bench::Kind::kVisualBoost });
#endif
        }
    }

    void VisualSnap::ArmOnArrival(const char* reason, bool restartExposure)
    {
        bool lumOk = false;
        {
            std::scoped_lock lock{ m_mutex };
            m_tracker.Arm(restartExposure);
            if (restartExposure) {
                lumOk = WriteMainSceneInitHistoryFlag();
            }
            ApplyCaptureAndOverridesLocked(restartExposure);
        }
        REX::DEBUG("[VisualSnap] ARMED reason='{}' bInitHistory={}", reason, lumOk);
    }

    void VisualSnap::OnFrame()
    {
        std::scoped_lock lock{ m_mutex };
        if (!m_tracker.active) {
            return;
        }
        const auto tick = m_tracker.TickFrame();
        if (tick.reArmInitHistory) {
            (void)WriteMainSceneInitHistoryFlag();
        }
        if (tick.restorePreExposure || tick.restoreShadowGi) {
            ApplyRestoresLocked(tick.restorePreExposure, tick.restoreShadowGi);
        }
    }

    void VisualSnap::RestoreNow(const char* reason)
    {
        VisualSnapRestorePlan plan{};
        {
            std::scoped_lock lock{ m_mutex };
            plan = m_tracker.ForceRestore();
            ApplyRestoresLocked(plan.restorePreExposure, plan.restoreShadowGi);
        }
        if (plan.restorePreExposure || plan.restoreShadowGi) {
            REX::DEBUG("[VisualSnap] FORCE_RESTORE reason='{}' preExp={} shadowGi={}",
                reason ? reason : "", plan.restorePreExposure, plan.restoreShadowGi);
        }
    }
}
