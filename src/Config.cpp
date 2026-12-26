#include "Config.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

namespace OSF::Seamless
{
    namespace
    {
        [[nodiscard]] std::string Trim(std::string s)
        {
            const auto first = s.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) {
                return {};
            }
            const auto last = s.find_last_not_of(" \t\r\n");
            return s.substr(first, last - first + 1u);
        }

        [[nodiscard]] std::string ToLower(std::string s)
        {
            std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return s;
        }

        [[nodiscard]] bool ParseBool(const std::string& val, bool fallback)
        {
            const auto low = ToLower(Trim(val));
            if (low == "1" || low == "true" || low == "yes" || low == "on") {
                return true;
            }
            if (low == "0" || low == "false" || low == "no" || low == "off") {
                return false;
            }
            return fallback;
        }

#ifndef OSF_SEAMLESS_ENGINE_FREE
        [[nodiscard]] std::filesystem::path GetCurrentModuleDirectory()
        {
            HMODULE mod = nullptr;
            if (!::GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(&GetCurrentModuleDirectory),
                    &mod)) {
                return {};
            }
            wchar_t     buf[MAX_PATH * 4]{};
            const DWORD len = ::GetModuleFileNameW(mod, buf, static_cast<DWORD>(std::size(buf)));
            if (len == 0 || len >= std::size(buf)) {
                return {};
            }
            return std::filesystem::path(buf).parent_path();
        }
#endif
    }

    void ParseConfigStream(std::istream& input, RuntimeConfig& cfg)
    {
        std::string line;
        while (std::getline(input, line)) {
            if (const auto semi = line.find(';'); semi != std::string::npos) {
                line.erase(semi);
            }
            if (const auto hash = line.find('#'); hash != std::string::npos) {
                line.erase(hash);
            }
            line = Trim(std::move(line));
            if (line.empty() || line.front() == '[') {
                continue;
            }
            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                continue;
            }
            const auto key = ToLower(Trim(line.substr(0, eq)));
            const auto val = Trim(line.substr(eq + 1u));

            if (key == "benabled") {
                cfg.enabled = ParseBool(val, cfg.enabled);
            } else if (key == "bpreservetravelautosave") {
                cfg.preserveTravelAutosave = ParseBool(val, cfg.preserveTravelAutosave);
            } else if (key == "bblendlighting") {
                cfg.blendLighting = ParseBool(val, cfg.blendLighting);
            } else if (key == "blandedshiptransitions") {
                cfg.ship.landedEnabled = ParseBool(val, cfg.ship.landedEnabled);
            } else if (key == "blandedhomeshiponly") {
                cfg.ship.homeShipOnly = ParseBool(val, cfg.ship.homeShipOnly);
            } else if (key == "bdockedshiptransitions") {
                cfg.ship.dockedEnabled = ParseBool(val, cfg.ship.dockedEnabled);
            } else if (key == "bhorizontalbaywalkthrough") {
                cfg.ship.horizontalBayWalkThrough = ParseBool(val, cfg.ship.horizontalBayWalkThrough);
            } else if (key == "bladderhatchclimb") {
                cfg.ship.ladderHatchClimb = ParseBool(val, cfg.ship.ladderHatchClimb);
            } else if (key == "bkeepbayopenwhilenearship") {
                cfg.ship.keepBayOpenWhileNearShip = ParseBool(val, cfg.ship.keepBayOpenWhileNearShip);
            } else if (key == "blandingrampprompt") {
                cfg.ship.landingRampPrompt = ParseBool(val, cfg.ship.landingRampPrompt);
            }
        }
    }

    ConfigManager& ConfigManager::GetSingleton()
    {
        static ConfigManager instance;
        return instance;
    }

#ifndef OSF_SEAMLESS_ENGINE_FREE
    void ConfigManager::LoadFromPluginDirectory()
    {
        const auto    iniPath = GetCurrentModuleDirectory() / "OSF Seamless Spaceships.ini";
        std::ifstream in{ iniPath };
        if (!in) {
            REX::INFO("[Config] No INI found at '{}'; using defaults", iniPath.string());
            return;
        }

        RuntimeConfig config{};
        ParseConfigStream(in, config);
        Set(config);
        REX::INFO("[Config] Loaded '{}' (enabled={} travelAutosave={} blendLighting={} landed={} homeShipOnly={} docked={} walkThrough={} ladderClimb={} keepOpen={} rampPrompt={})",
            iniPath.string(), config.enabled, config.preserveTravelAutosave, config.blendLighting,
            config.ship.landedEnabled, config.ship.homeShipOnly, config.ship.dockedEnabled,
            config.ship.horizontalBayWalkThrough, config.ship.ladderHatchClimb, config.ship.keepBayOpenWhileNearShip,
            config.ship.landingRampPrompt);
    }
#endif
}
