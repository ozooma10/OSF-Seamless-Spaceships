#include "TestHarness.h"

#include <cstdio>

int main()
{
    TestCellClassification();
    TestLandedShipEligibility();
    TestDockedShipEligibility();
    TestShipDoorGeometryAndWalkThroughPolicy();
    TestBayDoorCallbacks();
    TestApproachPreMountAndHysteresis();
    TestLandedBoardingIntent();
    TestLandedApproachKinds();
    TestPerformanceMode();
    TestDelayedBoarding();
    TestAutosaveNpcAndVisualSnapPolicies();
    TestLightingBlend();
    TestDockedAirlockPolicyAndRefDeferral();

    TestDoorwayFrameAndSampling();
    TestCrossingAtSeam();
    TestBayHullSearch();
    TestWalkThroughStepAndContinuousArrival();
    TestArrivalDoorAutoCloseAndCameraTransform();
    TestCompanionEntrance();
    TestShipDoorAnimGraphRedirect();

    TestHatchShaft();
    TestOpenHatch();
    TestHatchPartsAndHulls();
    TestHatchLidMotion();
    TestRisingHatchLid();
    TestHatchLidPlacement();
    TestLadderRoutes();
    TestLadderApproach();
    TestLadderCamera();

    TestAirlockCycle();
    TestAirlockWaitsForShip();
    TestTakenRamp();
    TestSafeBay();
    TestAirlockWarning();
    TestAirlockHatch();
    TestBayRamps();

    TestAirlockParts();
    TestAirlockPlacement();
    TestBerthDeck();
    TestBerthClearance();
    TestBerthSurvey();
    TestBerthPassageways();
    TestAirlockView();
    TestAirlockSteps();
    TestAirlockDoors();
    TestAirlockDoorWait();

    TestConfigParsing();
    TestShippedIniDefaultParity();

    if (OSF::Seamless::Tests::g_failures == 0) {
        std::printf("ALL OSF SEAMLESS SPACESHIPS TESTS PASSED\n");
        return 0;
    }
    std::fprintf(stderr, "%d TEST FAILURE(S)\n", OSF::Seamless::Tests::g_failures);
    return OSF::Seamless::Tests::g_failures;
}
