#include "Crosshair.h"

#include "EngineBindings.h"
#include "HatchPolicy.h"
#include "LadderHatch.h"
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

        // Behind the opening of a hatch is the hull of its bay. Nobody can use that, but it gets the key press instead of the hatch.
        [[nodiscard]] bool IsLadderBay(std::uint32_t handle)
        {
            const auto ref = Engine::ResolveLinkedDoor(handle);
            const auto base = ref ? ref->GetBaseObject() : nullptr;
            return base && FindBayHull(base->GetFormID());
        }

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
                if (!player) {
                    return;
                }

                // The lid is out of the way, so the open hatch is used by looking at its ladder instead.
                const auto picked = ReadPicked(*pick);
                if (const auto hatch = LadderHatch::LookAtOpenHatch(*player, *viewPos, *viewDir)) {
                    // The one on the other side can be seen through the opening, and cannot be used from here.
                    const bool isHatch = picked == hatch->handle || picked == hatch->otherSide;
                    if (hatch->hasPrompt && (picked == 0u || isHatch || IsLadderBay(picked))) {
                        SetPicked(*pick, hatch->handle);
                    } else if (isHatch) {
                        SetPicked(*pick, 0u);
                    }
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
