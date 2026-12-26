#include "Crosshair.h"

#include "EngineBindings.h"
#include "LadderHatch.h"
#include "LandingRamp.h"

namespace OSF::Seamless::Crosshair
{
    namespace
    {
        [[nodiscard]] std::uint32_t ReadPicked(Engine::CrosshairPickView& pick)
        {
            const RE::BSAutoReadLock lock{ pick.lock };
            return pick.pickedHandle;
        }

        void SetPicked(Engine::CrosshairPickView& pick, std::uint32_t handle)
        {
            const RE::BSAutoWriteLock lock{ pick.lock };
            pick.pickedHandle = handle;
        }

        struct Pick
        {
            static void Modified(Engine::CrosshairPickView* pick, void* world, const RE::NiPoint3* viewPos, const RE::NiPoint3* viewDir,
                std::uint32_t layer, bool isScanner)
            {
                Original(pick, world, viewPos, viewDir, layer, isScanner);
                const auto* const player = RE::PlayerCharacter::GetSingleton();
                if (!player) {
                    return;
                }
                auto picked = ReadPicked(*pick);
                if (LandingRamp::IsOffLimits(picked)) {
                    SetPicked(*pick, 0u);
                    return;
                }
                if (isScanner) {
                    return;
                }

                // The lid is out of the way, so the open hatch is used by looking at its ladder instead.
                if (const auto hatch = LadderHatch::LookAtOpenHatch(*player, *viewPos, *viewDir)) {
                    if (picked == 0u && hatch->hasPrompt) {
                        SetPicked(*pick, hatch->handle);
                        return;
                    }
                    if (picked == hatch->handle && !hatch->hasPrompt) {
                        SetPicked(*pick, 0u);
                        picked = 0u;
                    }
                }

                // Look again, further away. Only the ramp may be used from there.
                auto* const reach = picked == 0u ? LandingRamp::FindReachToExtend(ToVec3(*viewPos), ToVec3(*viewDir)) : nullptr;
                if (!reach) {
                    return;
                }
                const float usualMeters = reach->GetFloat();
                if (usualMeters >= LandingRamp::kReachMeters) {
                    return;
                }
                reach->SetFloat(LandingRamp::kReachMeters);
                Original(pick, world, viewPos, viewDir, layer, isScanner);
                reach->SetFloat(usualMeters);
                if (const auto distant = ReadPicked(*pick); distant != 0u && !LandingRamp::IsUsable(distant)) {
                    Original(pick, world, viewPos, viewDir, layer, isScanner);
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::Player_UpdateCrosshairPick), Engine::Offsets::kUpdateCrosshairPickCall, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<Pick>();
    }
}
