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
        "\n"
        "[Ship]\n"
        "bLandedShipTransitions = false\n"
        "bDockedShipTransitions = 0\n"
        "bDockedAirlock = 1\n"
        "bHorizontalBayWalkThrough = 0\n"
        "bBayAirlock = 0\n"
        "bLadderHatchClimb = 0\n"
        "bLadderHatchAutoClimb = 1\n"
        "bLadderHatchJumpPrompt = 0\n"
        "bPerformanceMode = 1\n"
    };

    RuntimeConfig cfg{};
    ParseConfigStream(ss, cfg);

    CHECK(!cfg.enabled);
    CHECK(!cfg.ship.landedEnabled);
    CHECK(!cfg.ship.dockedEnabled);
    CHECK(cfg.ship.dockedAirlock);
    CHECK(!cfg.ship.horizontalBayWalkThrough);
    CHECK(!cfg.ship.bayAirlock);
    CHECK(!cfg.ship.ladderHatchClimb);
    CHECK(cfg.ship.ladderHatchAutoClimb);
    CHECK(!cfg.ship.ladderHatchJumpPrompt);
    CHECK(cfg.ship.performanceMode);

    // Anything that is not a yes or no leaves the default
    {
        std::istringstream bad{ "bEnabled = maybe\nbDockedAirlock = maybe\nbLadderHatchClimb = 2\nbLadderHatchAutoClimb = maybe\n" };
        RuntimeConfig      badCfg{};
        ParseConfigStream(bad, badCfg);
        CHECK(badCfg.enabled);
        CHECK(!badCfg.ship.dockedAirlock);
        CHECK(badCfg.ship.ladderHatchClimb);
        CHECK(!badCfg.ship.ladderHatchAutoClimb);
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
    CHECK(fromIni.ship.landedEnabled == defaults.ship.landedEnabled);
    CHECK(fromIni.ship.dockedEnabled == defaults.ship.dockedEnabled);
    CHECK(fromIni.ship.dockedAirlock == defaults.ship.dockedAirlock);
    CHECK(!fromIni.ship.dockedAirlock);
    CHECK(fromIni.ship.horizontalBayWalkThrough == defaults.ship.horizontalBayWalkThrough);
    CHECK(fromIni.ship.bayAirlock == defaults.ship.bayAirlock);
    CHECK(fromIni.ship.bayAirlock);
    CHECK(fromIni.ship.ladderHatchClimb == defaults.ship.ladderHatchClimb);
    CHECK(fromIni.ship.ladderHatchAutoClimb == defaults.ship.ladderHatchAutoClimb);
    CHECK(!fromIni.ship.ladderHatchAutoClimb);
    CHECK(fromIni.ship.ladderHatchJumpPrompt == defaults.ship.ladderHatchJumpPrompt);
    CHECK(fromIni.ship.performanceMode == defaults.ship.performanceMode);
    CHECK(!fromIni.ship.performanceMode);
}
