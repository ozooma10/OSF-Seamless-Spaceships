#pragma once

#include "ShipPolicy.h"

#include <atomic>
#include <istream>

namespace OSF::Seamless
{
    struct RuntimeConfig
    {
        bool                 enabled{ true };
        bool                 preserveTravelAutosave{ true };
        bool                 blendLighting{ true };
        ShipTransitionConfig ship{};

        bool operator==(const RuntimeConfig&) const = default;
    };

    // Pure engine-free INI stream parser (tested directly by unit tests).
    void ParseConfigStream(std::istream& input, RuntimeConfig& cfg);

    class ConfigManager
    {
    public:
        static ConfigManager& GetSingleton();

        // Only while the plugin loads.
        void LoadFromPluginDirectory();

        // For any thread. A copy, because the player can change settings in the middle of the game.
        [[nodiscard]] RuntimeConfig Get() const noexcept { return m_config.load(); }
        // Nothing may be open or under way that counts on a setting that changes. See ApplyChosenSettings.
        void                        Set(const RuntimeConfig& config) noexcept { m_config.store(config); }

    private:
        ConfigManager() = default;

        std::atomic<RuntimeConfig> m_config{};
    };
}
