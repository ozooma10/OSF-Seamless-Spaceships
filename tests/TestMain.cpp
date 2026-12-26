#include "TestHarness.h"

#include <cstdio>

int main()
{
    TestCellClassification();
    TestLandedShipEligibility();
    TestDockedShipEligibility();
    TestShipDoorGeometryAndWalkThroughPolicy();
    TestApproachPreMountAndHysteresis();
    TestLandedApproachKinds();
    TestAutosaveNpcAndVisualSnapPolicies();
    TestLightingBlend();

    TestDoorwayFrameAndSampling();
    TestCrossingAtSeam();
    TestWalkThroughStepAndContinuousArrival();
    TestArrivalDoorAutoCloseAndCameraTransform();
    TestCompanionEntrance();
    TestShipDoorAnimGraphRedirect();
    TestLandingRampUse();

    TestHatchShaft();
    TestOpenHatch();
    TestHatchPartsAndHulls();
    TestHatchLidMotion();
    TestHatchLidPlacement();
    TestHatchDeparture();
    TestLadderRoutes();
    TestLadderApproach();
    TestLadderCamera();

    TestConfigParsing();
    TestShippedIniDefaultParity();

    if (OSF::Seamless::Tests::g_failures == 0) {
        std::printf("ALL OSF SEAMLESS SPACESHIPS TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "%d TEST FAILURE(S)\n", OSF::Seamless::Tests::g_failures);
    return OSF::Seamless::Tests::g_failures;
}
