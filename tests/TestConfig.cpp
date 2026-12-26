#include "Config.h"
#include "TestHarness.h"

#include <fstream>
#include <sstream>

using namespace OSF::Seamless;

void TestConfigParsing()
{
    std::istringstream ss{
        "[General]\n"
        "bEnabled = 0 ; comment\n"
        "bPreserveTravelAutosave = false\n"
        "bBlendLighting = 0\n"
        "\n"
        "[Ship]\n"
        "bLandedShipTransitions = 0\n"
        "bLandedHomeShipOnly = 1\n"
        "bDockedShipTransitions = 0\n"
        "bHorizontalBayWalkThrough = 0\n"
        "bLadderHatchClimb = 0\n"
        "bKeepBayOpenWhileNearShip = 0\n"
        "bLandingRampPrompt = 0\n"
    };

    RuntimeConfig cfg{};
    ParseConfigStream(ss, cfg);

    CHECK(!cfg.enabled);
    CHECK(!cfg.preserveTravelAutosave);
    CHECK(!cfg.blendLighting);
    CHECK(!cfg.ship.landedEnabled);
    CHECK(cfg.ship.homeShipOnly);
    CHECK(!cfg.ship.dockedEnabled);
    CHECK(!cfg.ship.horizontalBayWalkThrough);
    CHECK(!cfg.ship.ladderHatchClimb);
    CHECK(!cfg.ship.keepBayOpenWhileNearShip);
    CHECK(!cfg.ship.landingRampPrompt);

    // Anything that is not a yes or no leaves the default
    {
        std::istringstream bad{ "bEnabled = maybe\nbLandedHomeShipOnly = 2\n" };
        RuntimeConfig      badCfg{};
        ParseConfigStream(bad, badCfg);
        CHECK(badCfg.enabled);
        CHECK(!badCfg.ship.homeShipOnly);
    }
}

void TestShippedIniDefaultParity()
{
    std::ifstream ini{ "assets/OSF Seamless Spaceships.ini" };
    CHECK(ini.is_open());
    if (!ini.is_open()) {
        return;
    }

    RuntimeConfig defaults{};
    RuntimeConfig fromIni{};
    ParseConfigStream(ini, fromIni);

    CHECK(fromIni.enabled == defaults.enabled);
    CHECK(fromIni.preserveTravelAutosave == defaults.preserveTravelAutosave);
    CHECK(fromIni.blendLighting == defaults.blendLighting);
    CHECK(fromIni.ship.landedEnabled == defaults.ship.landedEnabled);
    CHECK(fromIni.ship.homeShipOnly == defaults.ship.homeShipOnly);
    CHECK(fromIni.ship.dockedEnabled == defaults.ship.dockedEnabled);
    CHECK(fromIni.ship.horizontalBayWalkThrough == defaults.ship.horizontalBayWalkThrough);
    CHECK(fromIni.ship.ladderHatchClimb == defaults.ship.ladderHatchClimb);
    CHECK(fromIni.ship.keepBayOpenWhileNearShip == defaults.ship.keepBayOpenWhileNearShip);
    CHECK(fromIni.ship.landingRampPrompt == defaults.ship.landingRampPrompt);
}
