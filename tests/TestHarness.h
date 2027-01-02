#pragma once

#include <cmath>
#include <cstdio>

namespace OSF::Seamless::Tests
{
    inline int g_failures = 0;

    inline void Check(bool cond, const char* expr, const char* file, int line)
    {
        if (!cond) {
            std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expr);
            ++g_failures;
        }
    }

    inline bool Near(float a, float b, float eps = 1e-3f) noexcept
    {
        return std::fabs(a - b) <= eps;
    }
}

#define CHECK(expr) ::OSF::Seamless::Tests::Check((expr), #expr, __FILE__, __LINE__)

void TestCellClassification();
void TestLandedShipEligibility();
void TestDockedShipEligibility();
void TestShipDoorGeometryAndWalkThroughPolicy();
void TestBayDoorCallbacks();
void TestApproachPreMountAndHysteresis();
void TestLandedBoardingIntent();
void TestLandedApproachKinds();
void TestPerformanceMode();
void TestDelayedBoarding();
void TestAutosaveNpcAndVisualSnapPolicies();
void TestLightingBlend();
void TestDockedAirlockPolicyAndRefDeferral();

void TestDoorwayFrameAndSampling();
void TestCrossingAtSeam();
void TestBayHullSearch();
void TestWalkThroughStepAndContinuousArrival();
void TestArrivalDoorAutoCloseAndCameraTransform();
void TestCompanionEntrance();
void TestShipDoorAnimGraphRedirect();

void TestHatchShaft();
void TestOpenHatch();
void TestHatchPartsAndHulls();
void TestHatchLidMotion();
void TestRisingHatchLid();
void TestHatchLidPlacement();
void TestLadderRoutes();
void TestLadderApproach();
void TestLadderCamera();

void TestAirlockCycle();
void TestAirlockWaitsForShip();
void TestTakenRamp();
void TestSafeBay();
void TestAirlockWarning();
void TestAirlockHatch();
void TestBayRamps();

void TestAirlockParts();
void TestAirlockPlacement();
void TestBerthDeck();
void TestBerthClearance();
void TestBerthSurvey();
void TestBerthPassageways();
void TestAirlockView();
void TestAirlockSteps();
void TestAirlockDoors();
void TestAirlockDoorWait();

void TestConfigParsing();
void TestShippedIniDefaultParity();
