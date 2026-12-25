#include "VisualSnap.h"

#include "Config.h"
#include "EngineBindings.h"

#include <algorithm>
#include <cstring>
#include <format>

namespace OSF::Seamless
{
    namespace
    {
        namespace VisualSnapIDs
        {
            inline constexpr std::uint64_t HDRHistogramReadLightAdapt_Exec = 141794;  // RVA 0x2986790
            inline constexpr std::uint64_t StreamlineDLSS_SetOptions = 144043;        // RVA 0x2A6F300
            inline constexpr std::uint64_t StaticShadowSched = 142055;                // RVA 0x29A4110
            inline constexpr std::uint64_t DynShadowSched = 142056;                   // RVA 0x29A4A60
            inline constexpr std::uint64_t ProbeSettingsApply2 = 128684;              // RVA 0x24AEBC0

            inline constexpr std::uint64_t SceneDB_Global = 837401;                   // RVA 0x5975168
            inline constexpr std::uint64_t StreamlineApplyPreExposure = 934923;       // RVA 0x5FAB188 (uint8_t)
            inline constexpr std::uint64_t StaticShadowMapRenderCount = 933705;       // RVA 0x5FA10A0 (uint32_t)
            inline constexpr std::uint64_t DynamicShadowFadeSeconds = 935050;         // RVA 0x5FAB6C8 (float)
            inline constexpr std::uint64_t DiffuseProbeFastConvergeCount = 930964;    // RVA 0x5F8E718 (uint32_t)
        }

        namespace VisualSnapOffsets
        {
            inline constexpr std::ptrdiff_t kHDRHistogramSceneDBLoad = 0x0071;        // 48 8B 05 <disp32>
            inline constexpr std::ptrdiff_t kStreamlinePreExpLoad = 0x06B1;           // 0F B6 05 <disp32>
            inline constexpr std::ptrdiff_t kStaticShadowCountLoad = 0x01C0;          // 8B 05 <disp32>
            inline constexpr std::ptrdiff_t kDynShadowFadeLoad = 0x0533;              // C5 FA 10 05 <disp32>
            inline constexpr std::ptrdiff_t kProbeFastConvergeLoad = 0x01CE;          // 8B 05 <disp32>
        }
    }

    VisualSnap& VisualSnap::GetSingleton()
    {
        static VisualSnap instance;
        return instance;
    }

    void VisualSnap::VerifyBindings() noexcept
    {
        // 1. HDRHistogramReadLightAdapt::Execute (ID 141794) -> SceneDB+0x130->+0x38->+0x08[idx*0x18+0x10]
        {
            static constexpr std::uint8_t kMovRaxRip[3] = { 0x48, 0x8B, 0x05 };
            static constexpr std::uint8_t kLoad130[7] = { 0x48, 0x8B, 0x88, 0x30, 0x01, 0x00, 0x00 };
            static constexpr std::uint8_t kLoad38[4] = { 0x4C, 0x8B, 0x49, 0x38 };
            static constexpr std::uint8_t kLoad08[4] = { 0x49, 0x8B, 0x49, 0x08 };
            static constexpr std::uint8_t kLoad10[5] = { 0x0F, 0xB6, 0x4C, 0xC1, 0x10 };

            const bool ripOk = Engine::VerifyRipTarget(
                "HDRHistogram->SceneDB",
                VisualSnapIDs::HDRHistogramReadLightAdapt_Exec,
                VisualSnapOffsets::kHDRHistogramSceneDBLoad,
                kMovRaxRip,
                sizeof(kMovRaxRip),
                VisualSnapIDs::SceneDB_Global);

            const auto fnAddr = REL::ID(VisualSnapIDs::HDRHistogramReadLightAdapt_Exec).address();
            m_status.lumInitHistoryVerified =
                ripOk &&
                Engine::IsReadableRange(fnAddr + 0x78u, 0x30u) &&
                std::memcmp(reinterpret_cast<const void*>(fnAddr + 0x78u), kLoad130, sizeof(kLoad130)) == 0 &&
                std::memcmp(reinterpret_cast<const void*>(fnAddr + 0x7Fu), kLoad38, sizeof(kLoad38)) == 0 &&
                std::memcmp(reinterpret_cast<const void*>(fnAddr + 0x93u), kLoad08, sizeof(kLoad08)) == 0 &&
                std::memcmp(reinterpret_cast<const void*>(fnAddr + 0x9Cu), kLoad10, sizeof(kLoad10)) == 0;
        }

        // 2. bApplyPreExposure:Streamline (ID 934923)
        {
            static constexpr std::uint8_t kMovzxEaxRip[3] = { 0x0F, 0xB6, 0x05 };
            m_status.preExposureVerified = Engine::VerifyRipTarget(
                "StreamlineDLSS->bApplyPreExposure",
                VisualSnapIDs::StreamlineDLSS_SetOptions,
                VisualSnapOffsets::kStreamlinePreExpLoad,
                kMovzxEaxRip,
                sizeof(kMovzxEaxRip),
                VisualSnapIDs::StreamlineApplyPreExposure);
        }

        // 3. uStaticShadowMapRenderCount:Shadows (ID 933705)
        {
            static constexpr std::uint8_t kMovEaxRip[2] = { 0x8B, 0x05 };
            m_status.staticShadowVerified = Engine::VerifyRipTarget(
                "StaticShadowSched->uStaticShadowMapRenderCount",
                VisualSnapIDs::StaticShadowSched,
                VisualSnapOffsets::kStaticShadowCountLoad,
                kMovEaxRip,
                sizeof(kMovEaxRip),
                VisualSnapIDs::StaticShadowMapRenderCount);
        }

        // 4. fDynamicShadowFadeSeconds:Shadows (ID 935050)
        {
            static constexpr std::uint8_t kVmovssXmm0Rip[4] = { 0xC5, 0xFA, 0x10, 0x05 };
            m_status.dynShadowFadeVerified = Engine::VerifyRipTarget(
                "DynShadowSched->fDynamicShadowFadeSeconds",
                VisualSnapIDs::DynShadowSched,
                VisualSnapOffsets::kDynShadowFadeLoad,
                kVmovssXmm0Rip,
                sizeof(kVmovssXmm0Rip),
                VisualSnapIDs::DynamicShadowFadeSeconds);
        }

        // 5. uDiffuseProbeGridFastConvergeFrameUpdateCount_HighSpec (ID 930964)
        {
            static constexpr std::uint8_t kMovEaxRip[2] = { 0x8B, 0x05 };
            m_status.giConvergeVerified = Engine::VerifyRipTarget(
                "ProbeSettingsApply2->DiffuseProbeFastConvergeCount",
                VisualSnapIDs::ProbeSettingsApply2,
                VisualSnapOffsets::kProbeFastConvergeLoad,
                kMovEaxRip,
                sizeof(kMovEaxRip),
                VisualSnapIDs::DiffuseProbeFastConvergeCount);
        }

        REX::INFO("[VisualSnap] Verified bindings: lum={} preExp={} staticShad={} dynFade={} giConv={}",
            m_status.lumInitHistoryVerified,
            m_status.preExposureVerified,
            m_status.staticShadowVerified,
            m_status.dynShadowFadeVerified,
            m_status.giConvergeVerified);
    }

    bool VisualSnap::WriteMainSceneInitHistoryFlag() noexcept
    {
        if (!m_status.lumInitHistoryVerified) {
            return false;
        }
        const std::uint32_t sceneIdx = Engine::GetMainWorldSceneId();
        if (sceneIdx == 0xFFFFFFu || sceneIdx >= 64u) {
            return false;
        }

        static REL::Relocation<std::uintptr_t*> sceneDbPtr{ REL::ID(VisualSnapIDs::SceneDB_Global) };
        const std::uintptr_t                    sceneDb = sceneDbPtr ? *sceneDbPtr : 0u;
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
        if (restartExposure && m_status.preExposureVerified) {
            static REL::Relocation<std::uint8_t*> preExpPtr{ REL::ID(VisualSnapIDs::StreamlineApplyPreExposure) };
            if (preExpPtr && Engine::ProbeReadable(preExpPtr.address(), sizeof(std::uint8_t))) {
                if (!m_tracker.preExposureOverridden) {
                    m_tracker.savedPreExposure = *preExpPtr;
                }
                if (m_tracker.savedPreExposure != 0u) {
                    *preExpPtr = 0u;
                    m_tracker.preExposureOverridden = true;
                }
            }
        }

        const bool capture = !m_tracker.shadowGiOverridden;
        if (m_status.staticShadowVerified) {
            static REL::Relocation<std::uint32_t*> ptr{ REL::ID(VisualSnapIDs::StaticShadowMapRenderCount) };
            if (ptr && Engine::ProbeReadable(ptr.address(), sizeof(std::uint32_t))) {
                if (capture) {
                    m_tracker.savedStaticShadowCount = *ptr;
                }
                *ptr = (std::max)(m_tracker.savedStaticShadowCount, VisualSnapTracker::kBoostStaticShadowCount);
                m_tracker.shadowGiOverridden = true;
            }
        }

        if (m_status.dynShadowFadeVerified) {
            static REL::Relocation<float*> ptr{ REL::ID(VisualSnapIDs::DynamicShadowFadeSeconds) };
            if (ptr && Engine::ProbeReadable(ptr.address(), sizeof(float))) {
                if (capture) {
                    m_tracker.savedDynShadowFadeSec = *ptr;
                }
                *ptr = VisualSnapTracker::kBoostDynShadowFadeSec;
                m_tracker.shadowGiOverridden = true;
            }
        }

        if (m_status.giConvergeVerified) {
            static REL::Relocation<std::uint32_t*> ptr{ REL::ID(VisualSnapIDs::DiffuseProbeFastConvergeCount) };
            if (ptr && Engine::ProbeReadable(ptr.address(), sizeof(std::uint32_t))) {
                if (capture) {
                    m_tracker.savedGiConvergeCount = *ptr;
                }
                *ptr = (std::max)(m_tracker.savedGiConvergeCount, VisualSnapTracker::kBoostGiConvergeCount);
                m_tracker.shadowGiOverridden = true;
            }
        }
    }

    void VisualSnap::ApplyRestoresLocked(bool restorePreExposure, bool restoreShadowGi) noexcept
    {
        if (restorePreExposure && m_status.preExposureVerified) {
            static REL::Relocation<std::uint8_t*> preExpPtr{ REL::ID(VisualSnapIDs::StreamlineApplyPreExposure) };
            if (preExpPtr && Engine::ProbeReadable(preExpPtr.address(), sizeof(std::uint8_t))) {
                *preExpPtr = m_tracker.savedPreExposure;
            }
        }
        if (restoreShadowGi) {
            if (m_status.staticShadowVerified) {
                static REL::Relocation<std::uint32_t*> ptr{ REL::ID(VisualSnapIDs::StaticShadowMapRenderCount) };
                if (ptr && Engine::ProbeReadable(ptr.address(), sizeof(std::uint32_t))) {
                    *ptr = m_tracker.savedStaticShadowCount;
                }
            }
            if (m_status.dynShadowFadeVerified) {
                static REL::Relocation<float*> ptr{ REL::ID(VisualSnapIDs::DynamicShadowFadeSeconds) };
                if (ptr && Engine::ProbeReadable(ptr.address(), sizeof(float))) {
                    *ptr = m_tracker.savedDynShadowFadeSec;
                }
            }
            if (m_status.giConvergeVerified) {
                static REL::Relocation<std::uint32_t*> ptr{ REL::ID(VisualSnapIDs::DiffuseProbeFastConvergeCount) };
                if (ptr && Engine::ProbeReadable(ptr.address(), sizeof(std::uint32_t))) {
                    *ptr = m_tracker.savedGiConvergeCount;
                }
            }
        }
    }

    void VisualSnap::ArmOnArrival(const char* reason, bool restartExposure)
    {
        const auto cfg = ConfigManager::GetSingleton().Snapshot();
        if (!cfg.instantVisualSnap || !m_status.AnyVerified()) {
            return;
        }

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
