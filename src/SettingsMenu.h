#pragma once

#include "Config.h"

#include <string>

// The page of this mod in OSF Settings, which is optional. What the player picks there counts instead of the same settings
// in the INI. The page itself is assets/settings/seamlessspaceships.json.
namespace OSF::Seamless::SettingsMenu
{
    // Once all plugins have loaded. Reads what the player picked in an earlier session.
    void Connect();

    // The game's language, such as "de". Empty without OSF Settings. Call Connect first.
    [[nodiscard]] std::string ReadLanguage();

    // The config with what the player has picked. The same config without OSF Settings. For any thread.
    [[nodiscard]] RuntimeConfig WithChoices(RuntimeConfig config) noexcept;
}
