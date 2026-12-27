#include "Crosshair.h"

#include "EngineBindings.h"
#include "HatchPolicy.h"
#include "LadderHatch.h"
#include "LandingRamp.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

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

        // True if that is what the crosshair was on.
        bool DropBarredRamp(Engine::CrosshairPickView& pick)
        {
            if (LandingRamp::Classify(ReadPicked(pick)) != LandingRamp::Kind::kBarred) {
                return false;
            }
            SetPicked(pick, 0u);
            return true;
        }

        // Behind the opening of a hatch is the hull of its bay. Nobody can use that, but it gets the key press instead of the hatch.
        [[nodiscard]] bool IsLadderBay(std::uint32_t handle)
        {
            const auto ref = Engine::ResolveLinkedDoor(handle);
            const auto base = ref ? ref->GetBaseObject() : nullptr;
            return base && FindBayHull(base->GetFormID());
        }

        // Looking further away costs one or two more of the game's own looks. So while there is no ramp to be found, it is not
        // done every time. Game thread only.
        constexpr double kDistantLookIntervalMs = 100.0;
        double           g_nextDistantLookMs = 0.0;

        struct Pick
        {
            static void Modified(Engine::CrosshairPickView* pick, void* world, const RE::NiPoint3* viewPos, const RE::NiPoint3* viewDir,
                std::uint32_t layer, bool isScanner)
            {
                {
#ifdef OSF_SHIP_PROFILE
                    const Bench::Scope pickTime{ Bench::Kind::kPick };
#endif
                    Original(pick, world, viewPos, viewDir, layer, isScanner);
                }
                const auto* const player = RE::PlayerCharacter::GetSingleton();
                if (!player || DropBarredRamp(*pick)) {
                    return;
                }

                // The lid is out of the way, so the open hatch is used by looking at its ladder instead.
                auto picked = ReadPicked(*pick);
                if (const auto hatch = LadderHatch::LookAtOpenHatch(*player, *viewPos, *viewDir)) {
                    // The one on the other side can be seen through the opening, and cannot be used from here.
                    const bool isHatch = picked == hatch->handle || picked == hatch->otherSide;
                    if (hatch->hasPrompt && (picked == 0u || isHatch || IsLadderBay(picked))) {
                        SetPicked(*pick, hatch->handle);
                        return;
                    }
                    if (isHatch) {
                        SetPicked(*pick, 0u);
                        picked = 0u;
                    }
                }

                // Look again, further away. Only the player's own ramp may be used from there.
                auto* const reach = picked == 0u ? LandingRamp::FindReachToExtend() : nullptr;
                const float usualMeters = reach ? reach->GetFloat() : 0.0f;
                const double nowMs = Engine::NowMs();
                if (!reach || usualMeters >= LandingRamp::kReachMeters || nowMs < g_nextDistantLookMs) {
                    return;
                }
#ifdef OSF_SHIP_PROFILE
                const Bench::Scope distantTime{ Bench::Kind::kDistantPick };
#endif
                reach->SetFloat(LandingRamp::kReachMeters);
                Original(pick, world, viewPos, viewDir, layer, isScanner);
                reach->SetFloat(usualMeters);
                const auto distant = ReadPicked(*pick);
                if (LandingRamp::Classify(distant) == LandingRamp::Kind::kOwn) {
                    return;  // the next look comes at once, or the prompt would flicker
                }
                g_nextDistantLookMs = nowMs + kDistantLookIntervalMs;
                if (distant != 0u) {
                    // At once, as others read it too. The third look puts the rest back as it was.
                    SetPicked(*pick, 0u);
                    Original(pick, world, viewPos, viewDir, layer, isScanner);
                }
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::Player_UpdateCrosshairPick), Engine::Offsets::kUpdateCrosshairPickCall, Modified };
        };

        // With the scanner open the game looks once more when it has found nothing.
        struct ScannerPick
        {
            static void Modified(Engine::CrosshairPickView* pick, void* world, const RE::NiPoint3* viewPos, const RE::NiPoint3* viewDir,
                std::uint32_t layer, bool isScanner)
            {
                Original(pick, world, viewPos, viewDir, layer, isScanner);
                (void)DropBarredRamp(*pick);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::Player_UpdateCrosshairPick), Engine::Offsets::kUpdateCrosshairScannerPickCall, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<Pick, ScannerPick>();
    }
}
