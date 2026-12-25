#pragma once

#include "DoorwayMath.h"
#include "ShipPolicy.h"

#include <istream>

namespace OSF::Seamless
{
    struct RuntimeConfig
    {
        bool                 enabled{ true };
        bool                 preserveTravelAutosave{ true };
        bool                 deferTravelAutosaveAtDoorway{ true };
        float                postLoadUpdateMs{ 2.0f };
        bool                 instantVisualSnap{ true };
        bool                 blendLighting{ true };
        ShipTransitionConfig ship{};
        WalkThroughConfig    walkThrough{};
    };

    // Pure engine-free INI stream parser (tested directly by unit tests).
    void ParseConfigStream(std::istream& input, RuntimeConfig& cfg);

    class ConfigManager
    {
    public:
        static ConfigManager& GetSingleton();

        // Only while the plugin loads, before any hook is in place. The config never changes after that, so every thread
        // can read it.
        void                               LoadFromPluginDirectory();
        [[nodiscard]] const RuntimeConfig& Get() const noexcept { return m_config; }

    private:
        ConfigManager() = default;

        RuntimeConfig m_config{};
    };
}
