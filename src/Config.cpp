#include "Config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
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

        [[nodiscard]] float ParseFloat(const std::string& val, float fallback, float minVal, float maxVal)
        {
            const auto trimmed = Trim(val);
            if (trimmed.empty()) {
                return fallback;
            }
            char*       endPtr = nullptr;
            const float parsed = std::strtof(trimmed.c_str(), &endPtr);
            if (endPtr == trimmed.c_str() || !endPtr || *endPtr != '\0' || !std::isfinite(parsed)) {
                return fallback;
            }
            return std::clamp(parsed, minVal, maxVal);
        }

        [[nodiscard]] std::uint32_t ParseUInt(
            const std::string& val,
            std::uint32_t      fallback,
            std::uint32_t      minVal,
            std::uint32_t      maxVal)
        {
            const auto trimmed = Trim(val);
            if (trimmed.empty() || trimmed.front() == '-') {
                return fallback;
            }
            const bool  isHex = trimmed.size() > 2u && trimmed[0] == '0' && (trimmed[1] == 'x' || trimmed[1] == 'X');
            const char* start = isHex ? (trimmed.c_str() + 2) : trimmed.c_str();
            char*       endPtr = nullptr;
            const auto  parsed = std::strtoull(start, &endPtr, isHex ? 16 : 10);
            if (endPtr == start || !endPtr || *endPtr != '\0') {
                return fallback;
            }
            const auto clamped = (std::min)(parsed, static_cast<unsigned long long>(maxVal));
            return std::clamp(static_cast<std::uint32_t>(clamped), minVal, maxVal);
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
            } else if (key == "bdefertravelautosaveatdoorway") {
                cfg.deferTravelAutosaveAtDoorway = ParseBool(val, cfg.deferTravelAutosaveAtDoorway);
            } else if (key == "fseamlesspostloadupdatems") {
                cfg.postLoadUpdateMs = ParseFloat(val, cfg.postLoadUpdateMs, -1.0f, 500.0f);
            } else if (key == "binstantvisualsnap") {
                cfg.instantVisualSnap = ParseBool(val, cfg.instantVisualSnap);
            } else if (key == "bblendlighting") {
                cfg.blendLighting = ParseBool(val, cfg.blendLighting);
            } else if (key == "blandedshiptransitions") {
                cfg.ship.landedEnabled = ParseBool(val, cfg.ship.landedEnabled);
            } else if (key == "blandedhomeshiponly") {
                cfg.ship.homeShipOnly = ParseBool(val, cfg.ship.homeShipOnly);
            } else if (key == "blandedcockpitboard") {
                cfg.ship.landedCockpitBoard = ParseBool(val, cfg.ship.landedCockpitBoard);
            } else if (key == "blandedcockpitexit") {
                cfg.ship.landedCockpitExit = ParseBool(val, cfg.ship.landedCockpitExit);
            } else if (key == "bdockedshiptransitions") {
                cfg.ship.dockedEnabled = ParseBool(val, cfg.ship.dockedEnabled);
            } else if (key == "bdockedcockpitboard") {
                cfg.ship.dockedCockpitBoard = ParseBool(val, cfg.ship.dockedCockpitBoard);
            } else if (key == "bdockedcockpitreturn") {
                cfg.ship.dockedCockpitReturn = ParseBool(val, cfg.ship.dockedCockpitReturn);
            } else if (key == "bhorizontalbaywalkthrough") {
                cfg.ship.horizontalBayWalkThrough = ParseBool(val, cfg.ship.horizontalBayWalkThrough);
            } else if (key == "bhorizontalbayreturnview") {
                cfg.ship.horizontalBayReturnView = ParseBool(val, cfg.ship.horizontalBayReturnView);
            } else if (key == "bverticalbayapproachpremount") {
                cfg.ship.verticalBayApproachPreMount = ParseBool(val, cfg.ship.verticalBayApproachPreMount);
            } else if (key == "bhorizontalbayapproachpremount") {
                cfg.ship.horizontalBayApproachPreMount = ParseBool(val, cfg.ship.horizontalBayApproachPreMount);
            } else if (key == "bdockedapproachpremount") {
                cfg.ship.dockedApproachPreMount = ParseBool(val, cfg.ship.dockedApproachPreMount);
            } else if (key == "fapproachpremountradiusmeters") {
                cfg.ship.approachPreMountRadiusMeters = ParseFloat(val, cfg.ship.approachPreMountRadiusMeters, 3.0f, 60.0f);
            } else if (key == "fapproachcancelradiusmeters") {
                cfg.ship.approachCancelRadiusMeters = ParseFloat(val, cfg.ship.approachCancelRadiusMeters, 5.0f, 120.0f);
            } else if (key == "fdockedpartnerpremountradiusmeters") {
                cfg.ship.dockedPartnerPreMountRadiusMeters = ParseFloat(val, cfg.ship.dockedPartnerPreMountRadiusMeters, 5.0f, 100.0f);
            } else if (key == "upremountminfreemb") {
                cfg.ship.preMountMinFreeMB = ParseUInt(val, cfg.ship.preMountMinFreeMB, 0u, 32768u);
            } else if (key == "bkeepbayopenwhilenearship") {
                cfg.ship.keepBayOpenWhileNearShip = ParseBool(val, cfg.ship.keepBayOpenWhileNearShip);
            } else if (key == "fbaykeepopenradiusmeters") {
                cfg.ship.bayKeepOpenRadiusMeters = ParseFloat(val, cfg.ship.bayKeepOpenRadiusMeters, 8.0f, 80.0f);
            }
        }

        if (cfg.ship.approachCancelRadiusMeters < cfg.ship.approachPreMountRadiusMeters + 2.0f) {
            cfg.ship.approachCancelRadiusMeters = cfg.ship.approachPreMountRadiusMeters + 2.0f;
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

        RuntimeConfig loaded{};
        ParseConfigStream(in, loaded);
        {
            std::scoped_lock lock{ m_mutex };
            m_config = loaded;
        }
        REX::INFO("[Config] Loaded '{}' (enabled={} landed={} docked={} walkThrough={} returnBay={} preMount=({},{},{}) keepOpen=({},r={:.1f}) minFreeMB={})",
            iniPath.string(), loaded.enabled, loaded.ship.landedEnabled, loaded.ship.dockedEnabled,
            loaded.ship.horizontalBayWalkThrough, loaded.ship.horizontalBayReturnView,
            loaded.ship.verticalBayApproachPreMount, loaded.ship.horizontalBayApproachPreMount,
            loaded.ship.dockedApproachPreMount,
            loaded.ship.keepBayOpenWhileNearShip, loaded.ship.bayKeepOpenRadiusMeters,
            loaded.ship.preMountMinFreeMB);
    }
#endif

    RuntimeConfig ConfigManager::Snapshot() const
    {
        std::scoped_lock lock{ m_mutex };
        return m_config;
    }
}
