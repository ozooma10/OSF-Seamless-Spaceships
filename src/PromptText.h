#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

// What the buttons at doors and hatches say, in every language the game comes in. OSF Settings only translates the page of a mod,
// from the files in assets/translations, but it names the game's language. Engine-free.
namespace OSF::Seamless
{
    enum class PromptText : std::uint8_t
    {
        kGameDefault = 0,  // leaves the game's own text, such as Board or Exit
        kOpen,
        kClose,
        kClimb,  // up or down
        kJumpThrough,
        kLowerRamp,
        kRaisingRamp,  // while it moves, not a command
        kTotal
    };

    struct PromptLanguage
    {
        std::string_view code{};  // as in the game's sLanguage and the folders of assets/translations
        std::array<const char*, static_cast<std::size_t>(PromptText::kTotal)> texts{};  // in the order of PromptText

        [[nodiscard]] constexpr const char* Get(PromptText text) const noexcept
        {
            return texts[static_cast<std::size_t>(text)];
        }
    };

    // "Open", "Close" and the words for ramp and ladder are the game's own. English comes first, as it stands in for the others.
    inline constexpr std::array kPromptLanguages{
        PromptLanguage{ "en", { "", "Open", "Close", "Climb", "Jump through", "Lower ramp", "Raising ramp" } },
        PromptLanguage{ "de", { "", "Öffnen", "Schließen", "Klettern", "Hindurchspringen", "Rampe senken", "Rampe fährt hoch" } },
        PromptLanguage{ "es", { "", "Abrir", "Cerrar", "Usar escalera", "Cruzar de un salto", "Bajar rampa", "Subiendo rampa" } },
        PromptLanguage{ "fr", { "", "Ouvrir", "Fermer", "Prendre l'échelle", "Passer d'un saut", "Abaisser la rampe", "La rampe remonte" } },
        PromptLanguage{ "it", { "", "Apri", "Chiudi", "Usa scala", "Attraversa con un salto", "Abbassa rampa", "Sollevamento rampa" } },
        PromptLanguage{ "ja", { "", "開く", "閉じる", "ハシゴを使う", "ジャンプで通り抜ける", "タラップを下ろす", "タラップ上昇中" } },
        PromptLanguage{ "pl", { "", "Otwórz", "Zamknij", "Użyj drabiny", "Przeskocz", "Opuść rampę", "Rampa się podnosi" } },
        PromptLanguage{ "ptbr", { "", "Abrir", "Fechar", "Usar escada", "Atravessar com um pulo", "Baixar rampa", "Subindo rampa" } },
        PromptLanguage{ "zhhans", { "", "打开", "关闭", "使用梯子", "跳跃通过", "放下舷梯", "舷梯正在升起" } }
    };

    [[nodiscard]] constexpr const PromptLanguage& FindPromptLanguage(std::string_view code) noexcept
    {
        const auto found = std::ranges::find(kPromptLanguages, code, &PromptLanguage::code);
        return found != kPromptLanguages.end() ? *found : kPromptLanguages.front();
    }
}
