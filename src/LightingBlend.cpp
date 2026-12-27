#include "LightingBlend.h"

#include "Config.h"
#include "EngineBindings.h"
#include "ShipPolicy.h"

#include <array>
#include <atomic>
#include <bit>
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

        struct SkyLight
        {
            std::optional<MainLight> shown;  // in the last picture
            std::optional<MainLight> old;    // what the blend started from
            MainLight                game;   // what the game last asked for
        };
        std::array<SkyLight, 2> g_skyLights;  // sun and moon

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

        // The game sets both lights anew in every frame, before it gets to the look, so nothing has to be put back.
        void ShowSkyLight(SkyLight& state, Engine::SkyLightView* skyLight, bool isBlending)
        {
            auto* const light = skyLight ? skyLight->light : nullptr;
            if (!light) {
                state = {};
                return;
            }
            const MainLight found{ std::bit_cast<std::array<float, 12>>(light->local.rotate), light->color, light->dimmer };
            // While the game is paused it may leave the lights alone, and then this is what the last picture put there.
            if (found != state.shown) {
                state.game = found;
            }
            state.shown = found;
            if (!isBlending || !state.old) {
                return;
            }

            static const REL::Relocation<void(Engine::SkyLightView*, float, bool)> setDimmer{ REL::ID(Engine::IDs::SetSkyLightDimmer) };
            state.shown = HandOverLight(*state.old, state.game, g_share);
            light->local.rotate = std::bit_cast<RE::NiMatrix3>(state.shown->rotation);
            light->color = state.shown->color;
            setDimmer(skyLight, state.shown->dimmer, true);  // true also sends the light to the renderer
        }

        void ShowSkyLights(bool isBlending)
        {
            const auto* const tes = RE::TES::GetSingleton();
            auto* const       sky = tes ? tes->sky : nullptr;
            auto* const       sun = sky ? static_cast<Engine::SkyLightView*>(sky->unk148) : nullptr;
            auto* const       moon = sky ? *reinterpret_cast<Engine::SkyLightView**>(sky->pad150) : nullptr;
            ShowSkyLight(g_skyLights[0], sun, isBlending);
            ShowSkyLight(g_skyLights[1], moon, isBlending);
        }

        // The last step before the look goes to the renderer. Weather and screen effects are already in it.
        struct FinishedLook
        {
            static void Modified(void* sceneLighting, Look* look)
            {
                const bool isBlending = g_blending;
                if (isBlending) {
                    AdvanceBlend();
                    if (g_share < 1.0f) {
                        static const REL::Relocation<void(Look*, const Look*, const Look*, float)> blend{
                            REL::ID(Engine::IDs::BlendImageSpaces)
                        };
                        const Look newLook = *look;
                        blend(look, &g_oldLook, &newLook, g_share);
                    }
                }
                ShowSkyLights(isBlending);
                g_shownLook = *look;
                Original(sceneLighting, look);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::MainUpdateLighting), Engine::Offsets::kUpdateLightingImageSpaceCall, Modified };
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

            static inline REL::THook Original{ REL::ID(Engine::IDs::PushSceneLighting), Engine::Offsets::kPushLightingColorGradeCall, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<FinishedLook, FinishedColorGrade>();
    }

    void Start()
    {
        if (!g_shownLook || !ConfigManager::GetSingleton().Get().blendLighting) {
            return;
        }
        g_oldLook = *g_shownLook;
        Keep(g_oldGrade, g_shownGrade);
        for (auto& light : g_skyLights) {
            light.old = light.shown;
        }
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
