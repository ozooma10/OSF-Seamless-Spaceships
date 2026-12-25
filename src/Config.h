#pragma once

#include "DoorwayMath.h"
#include "ShipPolicy.h"

#include <istream>
#include <mutex>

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

        void                        LoadFromPluginDirectory();
        [[nodiscard]] RuntimeConfig Snapshot() const;

    private:
        ConfigManager() = default;

        mutable std::mutex m_mutex;
        RuntimeConfig      m_config{};
    };
}
