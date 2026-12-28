#include "BayAirlockPolicy.h"
#include "TestHarness.h"

using namespace OSF::Seamless;

namespace
{
    using Action = AirlockCycle::Action;
    using Phase = AirlockCycle::Phase;
    using enum DoorOpenState;

    constexpr double kFrameMs = 100.0;

    // Someone who waits at the door
    [[nodiscard]] AirlockCycle::Input At(DoorOpenState ramp)
    {
        return { .ramp = ramp, .isPlayerWaiting = true, .dtMs = kFrameMs };
    }

    [[nodiscard]] AirlockCycle::Input BayInUse(DoorOpenState ramp)
    {
        return { .ramp = ramp, .isBayInUse = true, .isDoorAjar = true, .dtMs = kFrameMs };
    }

    // The time until the cycle wants something, or 60 s when it never does
    double WaitFor(AirlockCycle& cycle, const AirlockCycle::Input& input, Action& action)
    {
        double waitedMs = 0.0;
        do {
            action = cycle.Update(input);
            waitedMs += input.dtMs;
        } while (action == Action::kNone && cycle.GetPhase() != Phase::kIdle && waitedMs < 60000.0);
        return waitedMs;
    }

    void LowerAgain(AirlockCycle& cycle)
    {
        CHECK(cycle.GetPhase() == Phase::kLowering);
        CHECK(!cycle.IsBusy());
        CHECK(!cycle.IsSealed());
        CHECK(cycle.Update(At(kClosed)) == Action::kLowerRamp);
        CHECK(cycle.Update(At(kClosed)) == Action::kNone);
        CHECK(cycle.Update(At(kOpening)) == Action::kNone);
        CHECK(cycle.Update(At(kOpen)) == Action::kNone);
        CHECK(cycle.GetPhase() == Phase::kIdle);
    }
}

void TestAirlockCycle()
{
    // Boarding
    {
        AirlockCycle cycle;
        CHECK(cycle.Update(At(kOpen)) == Action::kNone);
        cycle.Start(true);
        CHECK(cycle.IsBusy());
        CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
        CHECK(cycle.Update(At(kOpen)) == Action::kNone);
        CHECK(cycle.Update(At(kClosing)) == Action::kNone);
        CHECK(!cycle.IsSealed());
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsSealed() && cycle.IsBusy() && cycle.IsBoarding());
        // However long the player leaves the door open
        for (int i = 0; i < 1000; ++i) {
            CHECK(cycle.Update(BayInUse(kClosed)) == Action::kNone);
        }
        CHECK(cycle.IsSealed());
        CHECK(cycle.Update(At(kClosed)) == Action::kNone);
        LowerAgain(cycle);
    }

    // Leaving, where the ramp is up at once
    {
        AirlockCycle cycle;
        cycle.Start(false);
        CHECK(cycle.Update(At(kOpen)) == Action::kNone);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsSealed() && !cycle.IsBoarding());
    }

    // Leaving, where it has to move after all
    {
        AirlockCycle cycle;
        Action       action{};
        cycle.Start(false);
        CHECK(WaitFor(cycle, At(kOpen), action) <= 500.0);
        CHECK(action == Action::kRaiseRamp);
        CHECK(cycle.Update(At(kClosing)) == Action::kNone);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsSealed());
    }

    // A ramp that does not start, or never arrives, does not keep anyone out
    for (const auto stuck : { kOpen, kClosing, kNone }) {
        AirlockCycle cycle;
        Action       action{};
        cycle.Start(true);
        CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
        CHECK(WaitFor(cycle, At(stuck), action) <= 10000.0);
        CHECK(action == Action::kOpenDoor);
        CHECK(!cycle.IsSealed());
        CHECK(cycle.IsBusy());
    }

    // A door that would not open, and one that never reports itself shut, do not keep the ramp up
    {
        AirlockCycle cycle;
        Action       action{};
        cycle.Start(true);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.Update(At(kClosed)) == Action::kNone);
        LowerAgain(cycle);

        cycle.Start(true);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        auto ajar = At(kClosed);
        ajar.isDoorAjar = true;
        CHECK(cycle.Update(ajar) == Action::kNone);
        CHECK(cycle.IsSealed());
        CHECK(WaitFor(cycle, ajar, action) <= 6000.0);
        CHECK(action == Action::kLowerRamp);
    }

    // The player walks off while the ramp moves. It has to arrive before it can turn back.
    {
        AirlockCycle cycle;
        cycle.Start(true);
        CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
        auto gone = At(kClosing);
        gone.isPlayerWaiting = false;
        CHECK(cycle.Update(gone) == Action::kGiveUp);
        CHECK(cycle.Update(gone) == Action::kNone);
        LowerAgain(cycle);

        // Before it has even started
        cycle.Start(true);
        CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
        gone.ramp = kOpen;
        CHECK(cycle.Update(gone) == Action::kGiveUp);
        CHECK(cycle.Update(gone) == Action::kNone);
        CHECK(cycle.Update(At(kClosing)) == Action::kNone);
        LowerAgain(cycle);
    }

    // A ramp that does not come down is put there
    for (const auto stuck : { kClosed, kOpening, kNone }) {
        AirlockCycle cycle;
        Action       action{};
        cycle.Start(true);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.Update(At(kClosed)) == Action::kNone);
        CHECK(cycle.Update(At(kClosed)) == Action::kLowerRamp);
        CHECK(WaitFor(cycle, At(stuck), action) <= 10000.0);
        CHECK(action == Action::kDropRamp);
        CHECK(cycle.GetPhase() == Phase::kIdle);
    }

    // Back at the door while the ramp still comes down
    {
        AirlockCycle cycle;
        cycle.Start(false);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.Update(At(kClosed)) == Action::kNone);
        CHECK(cycle.Update(At(kClosed)) == Action::kLowerRamp);
        cycle.Start(true);
        for (int i = 0; i < 60; ++i) {
            CHECK(cycle.Update(At(kOpening)) == Action::kNone);
        }
        CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsSealed() && cycle.IsBoarding());
    }
}

void TestBayRamps()
{
    // As the Taiyo and Stroud bays have them, with the ramp to the north or the west of the door
    const auto* const taiyo = FindBayRampSpec(0x001721E1u);
    const auto* const stroud = FindBayRampSpec(0x0016C025u);
    CHECK(taiyo && stroud);
    CHECK(!FindBayRampSpec(0u));
    if (!taiyo || !stroud) {
        return;
    }
    const Vec3 taiyoDoor{ 100.0f, 50.0f, 10.0f };
    const Vec3 taiyoRamp{ 100.0f, 53.40f, 11.20f };
    const Vec3 stroudDoor{ 3.80f, 0.0f, -1.25f };
    const Vec3 stroudRamp{};
    CHECK(IsBayRamp(taiyo->rampBaseFormId) && IsBayRamp(stroud->rampBaseFormId) && !IsBayRamp(0u));
    CHECK(IsRampOfBay(*taiyo, taiyo->rampBaseFormId, taiyoDoor, taiyoRamp));
    CHECK(IsRampOfBay(*stroud, stroud->rampBaseFormId, stroudDoor, stroudRamp));
    CHECK(!IsRampOfBay(*taiyo, stroud->rampBaseFormId, taiyoDoor, taiyoRamp));
    CHECK(!IsRampOfBay(*taiyo, taiyo->rampBaseFormId, taiyoDoor, { 100.0f, 55.0f, 11.20f }));

    // At the door, on the ramp, next to it, past it, on the roof, and behind the door
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 52.0f, 10.0f }));
    CHECK(IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 101.0f, 56.0f, 9.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 103.0f, 56.0f, 8.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 62.0f, 7.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 56.0f, 17.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 44.0f, 10.0f }));
    CHECK(IsOnBayRamp(*stroud, stroudDoor, stroudRamp, { -3.0f, 1.0f, -3.0f }));
    CHECK(!IsOnBayRamp(*stroud, stroudDoor, stroudRamp, { 0.0f, 0.0f, -1.25f }));

    // A companion comes straight in, off the ramp, and not to where the player is.
    const auto isAt = [](const Vec3& spot, const Vec3& expected) {
        return std::hypot(spot.x - expected.x, spot.y - expected.y, spot.z - expected.z) < 0.01f;
    };
    const Vec3 atDoor{ 100.0f, 52.2f, 10.0f };
    CHECK(isAt(FindWayOffBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.5f, 57.0f, 9.0f }, atDoor), { 100.5f, 53.74f, 10.0f }));
    CHECK(isAt(FindWayOffBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 98.1f, 54.8f, 10.0f }, atDoor), { 99.1f, 53.74f, 10.0f }));
    CHECK(isAt(FindWayOffBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.5f, 57.0f, 9.0f }, { 100.4f, 53.74f, 10.0f }), { 99.2f, 53.74f, 10.0f }));
    CHECK(isAt(FindWayOffBayRamp(*stroud, stroudDoor, stroudRamp, { -2.0f, 0.5f, -2.0f }, { 1.6f, 0.0f, -1.25f }), { -0.24f, 0.5f, -1.25f }));
    for (const Vec3& pos : { Vec3{ 98.1f, 54.8f, 10.0f }, Vec3{ 101.0f, 60.0f, 8.0f } }) {
        CHECK(IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, pos));
        CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, FindWayOffBayRamp(*taiyo, taiyoDoor, taiyoRamp, pos, atDoor)));
    }

    CHECK(!ShouldShutAirlockDoor(true, true, 1000.0));
    CHECK(ShouldShutAirlockDoor(true, true, 1300.0));
    CHECK(!ShouldShutAirlockDoor(true, false, 1300.0));
    CHECK(ShouldShutAirlockDoor(true, false, 4000.0));
    CHECK(!ShouldShutAirlockDoor(false, true, 60000.0));
}
