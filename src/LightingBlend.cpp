#include "LightingBlend.h"

#include "Config.h"
#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <optional>

namespace OSF::Seamless::LightingBlend
{
    namespace
    {
        using Clock = std::chrono::steady_clock;

        // The game's image space. It also holds a name and a list, so a copy like this can only be read from, and only by
        // the game's blend, which leaves those two alone.
        struct alignas(8) Look
        {
            std::array<std::byte, 0x3C8> bytes;
        };
        static_assert(sizeof(ColorGrade) == 0x30 && offsetof(ColorGrade, tables) == 0x10);

        // The game moves the player before it works out the lighting of the frame, and both happen one after the other, so
        // only the switch below can be touched from elsewhere.
        std::atomic<bool> g_blending{ false };

        std::optional<Look> g_shownLook;  // in the last picture
        ColorGrade          g_shownGrade;
        Look                g_oldLook;  // what the blend started from
        ColorGrade          g_oldGrade;

        std::optional<Clock::time_point> g_firstPicture;  // of the new place
        float                            g_share{ 1.0f };  // of the new look in this picture
        std::uint32_t                    g_pictures{ 0 };

        // Holds on to the tables, and lets go of the ones that were there. Costs next to nothing if they are the same.
        void Keep(ColorGrade& kept, const ColorGrade& grade)
        {
            static const REL::Relocation<void(ColorGrade*, const ColorGrade*)> assignTables{
                REL::ID(Engine::IDs::AssignColorGradeTables)
            };
            kept.weights = grade.weights;
            assignTables(&kept, &grade);
        }

        void AdvanceBlend()
        {
            // The clock starts with the first picture, because the frame of the switch itself takes longer than others.
            const auto now = Clock::now();
            if (!g_firstPicture) {
                g_firstPicture = now;
            }
            const std::chrono::duration<float> elapsed = now - *g_firstPicture;
            g_share = LightingBlendShare(elapsed.count());
            ++g_pictures;
            if (g_share >= 1.0f) {
                g_blending = false;
                REX::INFO("[Light] Eased into the lighting of the new place: pictures={} ms={:.0f}", g_pictures, elapsed.count() * 1000.0f);
            }
        }

        // The last step before the look goes to the renderer. Weather and screen effects are already in it.
        struct FinishedLook
        {
            static void Modified(void* sceneLighting, Look* look)
            {
                if (g_blending) {
                    AdvanceBlend();
                    if (g_share < 1.0f) {
                        static const REL::Relocation<void(Look*, const Look*, const Look*, float)> blend{
                            REL::ID(Engine::IDs::BlendImageSpaces)
                        };
                        const Look newLook = *look;
                        blend(look, &g_oldLook, &newLook, g_share);
                    }
                }
                g_shownLook = *look;
                Original(sceneLighting, look);
            }

            static inline REL::Relocation<void(void*, Look*)> Original;
        };

        // The color grading goes to the renderer separately, right after the look. When the game lights the new place while
        // it still moves the player it leaves the grading out, so what is kept here is always from the last picture.
        struct FinishedColorGrade
        {
            static void Modified(const ColorGrade* grade, std::uint32_t view)
            {
                // Menus with a 3D scene of their own come by here too.
                static const REL::Relocation<std::uintptr_t*> mainGlobals{ REL::ID(Engine::IDs::RenderState_MainGlobals) };
                if (*mainGlobals == 0u || view != *reinterpret_cast<const std::uint32_t*>(*mainGlobals + 0x64u)) {
                    Original(grade, view);
                    return;
                }
                const auto shown = g_blending ? MixColorGrades(g_oldGrade, *grade, g_share) : *grade;
                Keep(g_shownGrade, shown);
                if (!g_blending) {
                    Keep(g_oldGrade, shown);
                }
                Original(&shown, view);
            }

            static inline REL::Relocation<void(const ColorGrade*, std::uint32_t)> Original;
        };
    }

    void InstallHooks()
    {
        using namespace Engine::IDs;
        using namespace Engine::Offsets;
        constexpr std::string_view kSudden = "the lighting changes within one frame";
        Engine::HookCall<FinishedLook>(MainUpdateLighting, kUpdateLightingImageSpaceCall, ImageSpaceToSceneLighting, kSudden);
        Engine::HookCall<FinishedColorGrade>(PushSceneLighting, kPushLightingColorGradeCall, PushColorGrade, kSudden);
    }

    void Start()
    {
        if (!g_shownLook || !ConfigManager::GetSingleton().Snapshot().blendLighting) {
            return;
        }
        g_oldLook = *g_shownLook;
        Keep(g_oldGrade, g_shownGrade);
        g_firstPicture.reset();
        g_share = 0.0f;
        g_pictures = 0u;
        g_blending = true;
    }

    void Stop() noexcept
    {
        g_blending = false;
    }
}
