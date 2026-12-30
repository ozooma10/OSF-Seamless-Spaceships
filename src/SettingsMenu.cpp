#include "SettingsMenu.h"

#include "OSF/OSFSettings.h"

#include <atomic>

namespace OSF::Seamless::SettingsMenu
{
    namespace
    {
        using OSFSettings::API::Status;

        constexpr auto kModId = "seamlessspaceships";  // the name of the page's file

        struct Choices
        {
            bool areRead{ false };
            bool enabled{ true };
            bool walkThrough{ true };
            bool bayAirlock{ true };
            bool ladderClimb{ true };
            bool autoClimb{ false };
            bool jumpPrompt{ true };
            bool performanceMode{ false };
        };

        OSFSettings::API::Client g_client;
        std::atomic<Choices>     g_choices{};

        [[nodiscard]] bool Read(const char* key, bool& value) noexcept
        {
            const auto status = g_client.GetBool(kModId, key, &value);
            if (status != Status::Ok) {
                REX::WARN("[Settings] Could not read '{}' (status {}), so nothing changes. Is {}.json installed?",
                    key, static_cast<std::uint32_t>(status), kModId);
            }
            return status == Status::Ok;
        }

        // OSF Settings calls this from a worker, once at first and then after every change. The game thread picks the
        // choices up from here.
        void OnChanged(const char*, const char*, void*) noexcept
        {
            Choices choices{ .areRead = true };
            if (Read("enabled", choices.enabled) && Read("walkThrough", choices.walkThrough) &&
                Read("bayAirlock", choices.bayAirlock) && Read("ladderClimb", choices.ladderClimb) &&
                Read("autoClimb", choices.autoClimb) && Read("jumpPrompt", choices.jumpPrompt) &&
                Read("performanceMode", choices.performanceMode)) {
                g_choices.store(choices);
            }
        }
    }

    void Connect()
    {
        if (!g_client.Init()) {
            REX::INFO("[Settings] OSF Settings is not installed, so only the INI counts");
            return;
        }
        if (g_client.IsReady()) {
            OnChanged(nullptr, nullptr, nullptr);  // before a save can load. The first call comes later
        }
        static OSFSettings::API::Subscription subscription{};  // kept for as long as the game runs
        if (const auto status = g_client.Subscribe(kModId, OnChanged, nullptr, &subscription); status != Status::Ok) {
            REX::WARN("[Settings] OSF Settings refused the connection (status {})", static_cast<std::uint32_t>(status));
        }
    }

    std::string ReadLanguage()
    {
        std::string language;
        if (g_client) {
            const auto status = g_client.GetLanguage(language);
            if (status != Status::Ok) {
                REX::WARN("[Settings] OSF Settings did not name the game's language (status {}), so door prompts are in English",
                    static_cast<std::uint32_t>(status));
            }
        }
        return language;
    }

    RuntimeConfig WithChoices(RuntimeConfig config) noexcept
    {
        if (const auto choices = g_choices.load(); choices.areRead) {
            config.enabled = choices.enabled;
            config.ship.horizontalBayWalkThrough = choices.walkThrough;
            config.ship.bayAirlock = choices.bayAirlock;
            config.ship.ladderHatchClimb = choices.ladderClimb;
            config.ship.ladderHatchAutoClimb = choices.autoClimb;
            config.ship.ladderHatchJumpPrompt = choices.jumpPrompt;
            config.ship.performanceMode = choices.performanceMode;
        }
        return config;
    }
}
