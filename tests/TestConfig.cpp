#include "Config.h"
#include "TestHarness.h"

#include <fstream>
#include <sstream>

using namespace OSF::Seamless;
using OSF::Seamless::Tests::Near;

void TestConfigParsingAndClamping()
{
    std::istringstream ss{
        "[General]\n"
        "bEnabled = 0 ; comment\n"
        "bPreserveTravelAutosave = false\n"
        "bDeferTravelAutosaveAtDoorway = off\n"
        "fSeamlessPostLoadUpdateMS = 9999.0 # clamped to 500\n"
        "bInstantVisualSnap = 0\n"
        "bBlendLighting = 0\n"
        "\n"
        "[Ship]\n"
        "bLandedShipTransitions = 0\n"
        "bLandedHomeShipOnly = 0\n"
        "bLandedCockpitBoard = 0\n"
        "bLandedCockpitExit = 0\n"
        "bDockedShipTransitions = 0\n"
        "bDockedCockpitBoard = 0\n"
        "bDockedCockpitReturn = 0\n"
        "bHorizontalBayWalkThrough = 0\n"
        "bHorizontalBayReturnView = 0\n"
        "bVerticalBayApproachPreMount = 0\n"
        "bHorizontalBayApproachPreMount = 0\n"
        "bDockedApproachPreMount = 0\n"
        "fApproachPreMountRadiusMeters = 25.0\n"
        "fApproachCancelRadiusMeters = 20.0\n"  // forced >= trigger + 2.0 (27.0)
        "fDockedPartnerPreMountRadiusMeters = 55.0\n"
        "uPreMountMinFreeMB = 4096\n"
        "bKeepBayOpenWhileNearShip = 0\n"
        "fBayKeepOpenRadiusMeters = 120.0\n"  // clamped to 80.0
    };

    RuntimeConfig cfg{};
    ParseConfigStream(ss, cfg);

    CHECK(!cfg.enabled);
    CHECK(!cfg.preserveTravelAutosave);
    CHECK(!cfg.deferTravelAutosaveAtDoorway);
    CHECK(Near(cfg.postLoadUpdateMs, 500.0f));
    CHECK(!cfg.instantVisualSnap);
    CHECK(!cfg.blendLighting);
    CHECK(!cfg.ship.landedEnabled);
    CHECK(!cfg.ship.homeShipOnly);
    CHECK(!cfg.ship.landedCockpitBoard);
    CHECK(!cfg.ship.landedCockpitExit);
    CHECK(!cfg.ship.dockedEnabled);
    CHECK(!cfg.ship.dockedCockpitBoard);
    CHECK(!cfg.ship.dockedCockpitReturn);
    CHECK(!cfg.ship.horizontalBayWalkThrough);
    CHECK(!cfg.ship.horizontalBayReturnView);
    CHECK(!cfg.ship.verticalBayApproachPreMount);
    CHECK(!cfg.ship.dockedApproachPreMount);
    CHECK(!cfg.ship.horizontalBayApproachPreMount);
    CHECK(Near(cfg.ship.approachPreMountRadiusMeters, 25.0f));
    CHECK(Near(cfg.ship.approachCancelRadiusMeters, 27.0f));
    CHECK(Near(cfg.ship.dockedPartnerPreMountRadiusMeters, 55.0f));
    CHECK(cfg.ship.preMountMinFreeMB == 4096u);
    CHECK(!cfg.ship.keepBayOpenWhileNearShip);
    CHECK(Near(cfg.ship.bayKeepOpenRadiusMeters, 80.0f));

    // The other end of the range
    {
        std::istringstream low{ "fBayKeepOpenRadiusMeters = 2.0\n" };
        RuntimeConfig      lowCfg{};
        ParseConfigStream(low, lowCfg);
        CHECK(Near(lowCfg.ship.bayKeepOpenRadiusMeters, 8.0f));
    }

    // Anything that is not a number leaves the default
    {
        std::istringstream bad{ "fApproachPreMountRadiusMeters = not_a_number\n" };
        RuntimeConfig      badCfg{};
        ParseConfigStream(bad, badCfg);
        CHECK(Near(badCfg.ship.approachPreMountRadiusMeters, RuntimeConfig{}.ship.approachPreMountRadiusMeters));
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
    CHECK(fromIni.deferTravelAutosaveAtDoorway == defaults.deferTravelAutosaveAtDoorway);
    CHECK(Near(fromIni.postLoadUpdateMs, defaults.postLoadUpdateMs));
    CHECK(fromIni.instantVisualSnap == defaults.instantVisualSnap);
    CHECK(fromIni.blendLighting == defaults.blendLighting);
    CHECK(fromIni.ship.landedEnabled == defaults.ship.landedEnabled);
    CHECK(fromIni.ship.homeShipOnly == defaults.ship.homeShipOnly);
    CHECK(fromIni.ship.landedCockpitBoard == defaults.ship.landedCockpitBoard);
    CHECK(fromIni.ship.landedCockpitExit == defaults.ship.landedCockpitExit);
    CHECK(fromIni.ship.dockedEnabled == defaults.ship.dockedEnabled);
    CHECK(fromIni.ship.dockedCockpitBoard == defaults.ship.dockedCockpitBoard);
    CHECK(fromIni.ship.dockedCockpitReturn == defaults.ship.dockedCockpitReturn);
    CHECK(fromIni.ship.horizontalBayWalkThrough == defaults.ship.horizontalBayWalkThrough);
    CHECK(fromIni.ship.horizontalBayReturnView == defaults.ship.horizontalBayReturnView);
    CHECK(fromIni.ship.verticalBayApproachPreMount == defaults.ship.verticalBayApproachPreMount);
    CHECK(fromIni.ship.horizontalBayApproachPreMount == defaults.ship.horizontalBayApproachPreMount);
    CHECK(fromIni.ship.dockedApproachPreMount == defaults.ship.dockedApproachPreMount);
    CHECK(Near(fromIni.ship.approachPreMountRadiusMeters, defaults.ship.approachPreMountRadiusMeters));
    CHECK(Near(fromIni.ship.approachCancelRadiusMeters, defaults.ship.approachCancelRadiusMeters));
    CHECK(Near(fromIni.ship.dockedPartnerPreMountRadiusMeters, defaults.ship.dockedPartnerPreMountRadiusMeters));
    CHECK(fromIni.ship.preMountMinFreeMB == defaults.ship.preMountMinFreeMB);
    CHECK(fromIni.ship.keepBayOpenWhileNearShip == defaults.ship.keepBayOpenWhileNearShip);
    CHECK(Near(fromIni.ship.bayKeepOpenRadiusMeters, defaults.ship.bayKeepOpenRadiusMeters));
}
