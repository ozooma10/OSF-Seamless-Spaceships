#include "PromptText.h"
#include "TestHarness.h"

using namespace OSF::Seamless;

void TestPromptTexts()
{
    // Every language has something to say for each button, and leaves only the game's own text alone.
    for (const auto& language : kPromptLanguages) {
        CHECK(&FindPromptLanguage(language.code) == &language);
        for (auto text = static_cast<std::size_t>(PromptText::kGameDefault); text < language.texts.size(); ++text) {
            CHECK(language.texts[text] && (language.texts[text][0] == '\0') == (text == 0u));
        }
    }

    CHECK(std::string_view{ FindPromptLanguage("en").Get(PromptText::kJumpThrough) } == "Jump through");
    CHECK(std::string_view{ FindPromptLanguage("de").Get(PromptText::kOpen) } == "\xC3\x96" "ffnen");  // the HUD wants UTF-8

    // English without OSF Settings and in the languages of other mods
    CHECK(FindPromptLanguage("").code == "en");
    CHECK(FindPromptLanguage("ko").code == "en");
}
