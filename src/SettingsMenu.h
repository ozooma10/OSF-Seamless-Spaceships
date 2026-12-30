#pragma once

#include "Config.h"

#include <string>

// The page of this mod in OSF Settings, which is optional. What the player picks there counts instead of the same settings
// in the INI. The page itself is assets/settings/seamlessspaceships.json.
namespace OSF::Seamless::SettingsMenu
{
    // Once all plugins have loaded. Reads what the player picked in an earlier session.
    void Connect();

    // One of the mod's own texts in the game's language, from "text" in assets/translations. In English without a translation,
    // and where OSF Settings is missing or too old to know them (1.4.1). For any thread, once connected.
    [[nodiscard]] std::string Translate(const char* key, const char* english);

    // The config with what the player has picked. The same config without OSF Settings. For any thread.
    [[nodiscard]] RuntimeConfig WithChoices(RuntimeConfig config) noexcept;
}
