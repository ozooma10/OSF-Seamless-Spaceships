#pragma once

#include "ShipPolicy.h"

#include <mutex>

namespace OSF::Seamless
{
    struct VisualSnapStatus
    {
        bool lumInitHistoryVerified{ false };
        bool preExposureVerified{ false };
        bool staticShadowVerified{ false };
        bool dynShadowFadeVerified{ false };
        bool giConvergeVerified{ false };

        [[nodiscard]] bool AnyVerified() const noexcept
        {
            return lumInitHistoryVerified || preExposureVerified ||
                   staticShadowVerified || dynShadowFadeVerified || giConvergeVerified;
        }
    };

    // Has shadows and indirect light settle within the first frames after an arrival (1-2 frame temporary override with
    // safe default restoration). The exposure can start over as well, which only suits a view that has nothing to do with
    // the one before it.
    class VisualSnap
    {
    public:
        static VisualSnap& GetSingleton();

        void VerifyBindings() noexcept;
        void ArmOnArrival(const char* reason, bool restartExposure);
        void OnFrame();
        void RestoreNow(const char* reason);

    private:
        VisualSnap() = default;
        ~VisualSnap() = default;

        bool WriteMainSceneInitHistoryFlag() noexcept;
        void ApplyCaptureAndOverridesLocked(bool restartExposure) noexcept;
        void ApplyRestoresLocked(bool restorePreExposure, bool restoreShadowGi) noexcept;

        VisualSnapStatus  m_status{};
        std::mutex        m_mutex;
        VisualSnapTracker m_tracker{};
    };
}
