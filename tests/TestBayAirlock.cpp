#include "BayAirlockPolicy.h"
#include "TestHarness.h"

#include <array>
#include <initializer_list>
#include <utility>
#include <vector>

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

void TestAirlockWaitsForShip()
{
    const auto notLoaded = [](DoorOpenState ramp) {
        auto input = At(ramp);
        input.isShipLoaded = false;
        return input;
    };

    // The ramp comes up at once, but the door only opens once the ship is there as well
    {
        AirlockCycle cycle;
        cycle.Start(true);
        CHECK(cycle.Update(notLoaded(kOpen)) == Action::kRaiseRamp);
        CHECK(cycle.Update(notLoaded(kClosing)) == Action::kNone);
        for (int i = 0; i < 10; ++i) {
            CHECK(cycle.Update(notLoaded(kClosed)) == Action::kNone);
            CHECK(cycle.GetPhase() == Phase::kRaising && cycle.IsBusy() && !cycle.IsSealed());
        }
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsSealed());
    }

    // However long the ramp takes, that time does not count as waiting for the ship
    {
        AirlockCycle cycle;
        cycle.Start(true);
        CHECK(cycle.Update(notLoaded(kOpen)) == Action::kRaiseRamp);
        for (int i = 0; i < 70; ++i) {
            CHECK(cycle.Update(notLoaded(kClosing)) == Action::kNone);
        }
        CHECK(cycle.Update(notLoaded(kClosed)) == Action::kNone);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
    }

    // The player turns back while the ramp is still up and the ship has already gone
    {
        AirlockCycle cycle;
        cycle.Start(false);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.Update(At(kClosed)) == Action::kNone);
        CHECK(cycle.GetPhase() == Phase::kLowering);
        cycle.Start(true);
        CHECK(cycle.Update(notLoaded(kClosed)) == Action::kNone);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsSealed());
    }

    // A ship that does not load keeps nobody in the bay, and neither does the wait for it
    {
        AirlockCycle cycle;
        Action       action{};
        cycle.Start(true);
        const double waitedMs = WaitFor(cycle, notLoaded(kClosed), action);
        CHECK(waitedMs >= 12000.0 && waitedMs <= 16000.0);
        CHECK(action == Action::kOpenDoor);
        CHECK(cycle.IsSealed());

        cycle.Start(true);
        CHECK(cycle.Update(notLoaded(kClosed)) == Action::kNone);
        auto gone = notLoaded(kClosed);
        gone.isPlayerWaiting = false;
        CHECK(cycle.Update(gone) == Action::kGiveUp);
        LowerAgain(cycle);
    }

    // It also waits where somebody keeps the ramp down, and then the bay is not sealed
    {
        AirlockCycle cycle;
        cycle.Start(true);
        auto taken = notLoaded(kOpen);
        taken.isRampTaken = true;
        CHECK(cycle.Update(taken) == Action::kNone);
        CHECK(cycle.IsBusy());
        taken.isShipLoaded = true;
        CHECK(cycle.Update(taken) == Action::kOpenDoor);
        CHECK(!cycle.IsSealed());
    }
}

void TestTakenRamp()
{
    const auto takenAt = [](DoorOpenState ramp) {
        auto input = At(ramp);
        input.isRampTaken = true;
        return input;
    };
    // The door opens, and after it has shut there is no ramp to bring down.
    const auto useWithoutRamp = [](AirlockCycle& cycle) {
        CHECK(!cycle.IsSealed() && cycle.IsBusy() && cycle.IsRampTaken());
        CHECK(cycle.Update(BayInUse(kOpen)) == Action::kNone);
        Action     action{};
        const auto waitedMs = WaitFor(cycle, At(kOpen), action);
        CHECK(waitedMs < 2000.0 && action == Action::kNone && cycle.GetPhase() == Phase::kIdle);
    };

    // Someone steps on it before it moves.
    AirlockCycle cycle;
    cycle.Start(true);
    CHECK(cycle.Update(takenAt(kOpen)) == Action::kOpenDoor);
    useWithoutRamp(cycle);

    // While it rises. It goes back even if they jump off again, and only once.
    cycle.Start(true);
    CHECK(!cycle.IsRampTaken());
    CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
    CHECK(cycle.Update(At(kClosing)) == Action::kNone);
    CHECK(cycle.Update(takenAt(kClosing)) == Action::kDropRamp);
    CHECK(cycle.Update(At(kClosing)) == Action::kNone);
    CHECK(cycle.Update(At(kOpen)) == Action::kOpenDoor);
    useWithoutRamp(cycle);

    // It has been told to come up, but does not move yet.
    cycle.Start(true);
    CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
    CHECK(cycle.Update(takenAt(kOpen)) == Action::kDropRamp);
    CHECK(cycle.Update(takenAt(kOpen)) == Action::kOpenDoor);

    // It does not go back. That keeps nobody out, and it still comes down in the end.
    Action action{};
    cycle.Start(true);
    CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
    CHECK(cycle.Update(takenAt(kClosing)) == Action::kDropRamp);
    CHECK(WaitFor(cycle, takenAt(kClosing), action) <= 1000.0);
    CHECK(action == Action::kOpenDoor && !cycle.IsSealed());
    CHECK(cycle.Update(At(kClosed)) == Action::kNone);
    LowerAgain(cycle);

    // The player walks off while someone else is on it.
    cycle.Start(true);
    CHECK(cycle.Update(At(kOpen)) == Action::kRaiseRamp);
    CHECK(cycle.Update(takenAt(kClosing)) == Action::kDropRamp);
    auto gone = At(kOpen);
    gone.isPlayerWaiting = false;
    CHECK(cycle.Update(gone) == Action::kGiveUp);

    // Nobody can be on it once it is up, and on the way out it is up at once.
    cycle.Start(true);
    CHECK(cycle.Update(takenAt(kClosed)) == Action::kOpenDoor);
    CHECK(cycle.IsSealed() && !cycle.IsRampTaken());
    cycle.Start(false);
    CHECK(cycle.Update(takenAt(kOpen)) == Action::kNone);
    CHECK(cycle.Update(takenAt(kClosed)) == Action::kOpenDoor);
    CHECK(cycle.IsSealed());

    // It waits for whoever is below it, but not for long: the player is locked in until it comes down.
    CHECK(cycle.Update(takenAt(kClosed)) == Action::kNone);
    CHECK(cycle.GetPhase() == Phase::kLowering);
    const double waitedMs = WaitFor(cycle, takenAt(kClosed), action);
    CHECK(waitedMs >= 2500.0 && waitedMs <= 3500.0 && action == Action::kLowerRamp);

    cycle.Start(false);
    CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
    CHECK(cycle.Update(takenAt(kClosed)) == Action::kNone);
    CHECK(cycle.Update(takenAt(kClosed)) == Action::kNone);
    CHECK(cycle.Update(At(kClosed)) == Action::kLowerRamp);
}

void TestSafeBay()
{
    // Whether the bay is safe at each of these moments, while the ramp is up and the door in use
    struct Moment
    {
        bool isDoorShutting;
        bool isPlayerInBay;
    };
    constexpr Moment kWaiting{ false, true };
    constexpr Moment kDoorShuts{ true, true };
    constexpr Moment kDoorIsShut = kWaiting;  // the ramp starts to come down more than half a second later
    constexpr Moment kAboard{ false, false };
    constexpr Moment kDoorShutsBehind{ true, false };

    const auto check = [](bool isBoarding, std::initializer_list<std::pair<Moment, bool>> moments) {
        AirlockCycle cycle;
        cycle.Start(isBoarding);
        CHECK(!cycle.IsBaySafe());
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsSealed() && cycle.IsBaySafe() == isBoarding);
        for (const auto& [moment, isSafe] : moments) {
            auto input = BayInUse(kClosed);
            input.isDoorShutting = moment.isDoorShutting;
            input.isPlayerInBay = moment.isPlayerInBay;
            CHECK(cycle.Update(input) == Action::kNone);
            CHECK(cycle.IsBaySafe() == isSafe);
        }
        CHECK(cycle.Update(At(kClosed)) == Action::kNone);
        CHECK(cycle.GetPhase() == Phase::kLowering && !cycle.IsBaySafe());
        // The next time starts anew.
        cycle.Start(true);
        CHECK(cycle.Update(At(kClosed)) == Action::kOpenDoor);
        CHECK(cycle.IsBaySafe());
    };
    // The player goes aboard, and companions wait to follow.
    check(true, { { kWaiting, true }, { kAboard, true }, { kDoorShutsBehind, true }, { kAboard, true } });
    // They change their mind in the bay, or come back out before the door has shut. Suits go on once, and stay on.
    check(true, { { kWaiting, true }, { kDoorShuts, false }, { kDoorIsShut, false } });
    check(true, { { kWaiting, true }, { kAboard, true }, { kWaiting, false }, { kDoorShuts, false }, { kDoorIsShut, false } });
    check(false, { { kAboard, false }, { kWaiting, false }, { kDoorShuts, false }, { kDoorIsShut, false } });
}

void TestAirlockWarning()
{
    // For somebody in the bay who changes their mind: once as the ramp comes up, and once as the door shuts. A walk-in door is
    // shut a moment before the ramp starts to come down.
    struct Moment
    {
        Phase phase;
        bool  isDoorShutting;
    };
    constexpr Moment moments[]{ { Phase::kRaising, false }, { Phase::kDoorInUse, false }, { Phase::kDoorInUse, true },
        { Phase::kDoorInUse, false }, { Phase::kLowering, false }, { Phase::kIdle, false } };
    bool wasWarning = false;
    int  timesRung = 0;
    for (const auto& moment : moments) {
        const bool isWarning = IsAirlockWarning(moment.phase, moment.isDoorShutting, true);
        timesRung += isWarning && !wasWarning ? 1 : 0;
        wasWarning = isWarning;
    }
    CHECK(timesRung == 2);

    // Nobody hears them from inside the ship.
    for (const auto phase : { Phase::kRaising, Phase::kDoorInUse, Phase::kLowering }) {
        CHECK(!IsAirlockWarning(phase, true, false));
    }
}

void TestAirlockHatch()
{
    // Someone who waits below the hatch, looks around, and at last goes up
    {
        AirlockHatchWatch watch;
        for (int i = 0; i < 1000; ++i) {
            CHECK(!watch.ShouldShut(true, 1.5f, kFrameMs));
        }
        for (int i = 0; i < 20; ++i) {
            CHECK(!watch.ShouldShut(true, 3.0f, kFrameMs));
        }
        CHECK(!watch.ShouldShut(true, 2.0f, kFrameMs));
        for (int i = 0; i < 20; ++i) {
            CHECK(!watch.ShouldShut(true, 3.0f, kFrameMs));
        }
        CHECK(!watch.ShouldShut(false, 0.0f, kFrameMs));
        watch.OnCrossed();
        for (int i = 0; i < 11; ++i) {
            CHECK(!watch.ShouldShut(true, 1.2f, kFrameMs));
        }
        CHECK(watch.ShouldShut(true, 1.2f, kFrameMs));
    }

    // Someone who is still over the opening, and then turns back
    {
        AirlockHatchWatch watch;
        watch.OnCrossed();
        for (int i = 0; i < 100; ++i) {
            CHECK(!watch.ShouldShut(false, 0.3f, kFrameMs));
        }
        watch.OnCrossed();
        CHECK(!watch.ShouldShut(true, 1.2f, kFrameMs));
    }

    // Whoever changes their mind steps back, and is let out
    {
        AirlockHatchWatch watch;
        for (int i = 0; i < 29; ++i) {
            CHECK(!watch.ShouldShut(true, 2.7f, kFrameMs));
        }
        CHECK(watch.ShouldShut(true, 2.7f, kFrameMs));
    }
}

void TestBayRamps()
{
    // As the Taiyo and Stroud bays have them, with the ramp to the north or the west of the door
    constexpr std::uint32_t kTaiyoDoor = 0x001721E1u;
    constexpr std::uint32_t kStroudDoor = 0x0016C025u;
    constexpr std::uint32_t kTaiyoRamp = 0x0013FA3Au;
    constexpr std::uint32_t kStroudRamp = 0x0013FA49u;
    const Vec3 taiyoDoor{ 100.0f, 50.0f, 10.0f };
    const Vec3 taiyoRamp{ 100.0f, 53.40f, 11.20f };
    const Vec3 stroudDoor{ 3.80f, 0.0f, -1.25f };
    const Vec3 stroudRamp{};
    CHECK(IsBayRamp(kTaiyoRamp) && IsBayRamp(kStroudRamp) && !IsBayRamp(0u));
    CHECK(HasBayRamp(kTaiyoDoor) && HasBayRamp(kStroudDoor) && !HasBayRamp(0u));
    const auto* const taiyo = FindBayRampSpec(kTaiyoDoor, taiyoDoor, kTaiyoRamp, taiyoRamp);
    const auto* const stroud = FindBayRampSpec(kStroudDoor, stroudDoor, kStroudRamp, stroudRamp);
    CHECK(taiyo && stroud);
    if (!taiyo || !stroud) {
        return;
    }
    CHECK(!FindBayRampSpec(kTaiyoDoor, taiyoDoor, kStroudRamp, taiyoRamp));
    CHECK(!FindBayRampSpec(kTaiyoDoor, taiyoDoor, kTaiyoRamp, { 100.0f, 55.0f, 11.20f }));

    // At the door, on the ramp, next to it, past it, on the roof, and behind the door
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 52.0f, 10.0f }));
    CHECK(IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 101.0f, 56.0f, 9.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 103.0f, 56.0f, 8.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 62.0f, 7.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 56.0f, 17.0f }));
    CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 44.0f, 10.0f }));
    CHECK(IsOnBayRamp(*stroud, stroudDoor, stroudRamp, { -3.0f, 1.0f, -3.0f }));
    CHECK(!IsOnBayRamp(*stroud, stroudDoor, stroudRamp, { 0.0f, 0.0f, -1.25f }));

    // In the bay, on the ramp, on the ground next to the ship, and on the floor above
    CHECK(IsInBay(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 52.0f, 10.0f }));
    CHECK(!IsInBay(*taiyo, taiyoDoor, taiyoRamp, { 101.0f, 56.0f, 9.0f }));
    CHECK(!IsInBay(*taiyo, taiyoDoor, taiyoRamp, { 101.0f, 52.0f, 7.8f }));
    CHECK(!IsInBay(*taiyo, taiyoDoor, taiyoRamp, { 104.0f, 52.0f, 10.0f }));
    CHECK(!IsInBay(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 52.0f, 13.5f }));

    // A companion comes straight in, off the ramp, and not to where the player is.
    const auto isAt = [](const Vec3& spot, const Vec3& expected) {
        return std::hypot(spot.x - expected.x, spot.y - expected.y, spot.z - expected.z) < 0.01f;
    };
    const Vec3 atDoor{ 100.0f, 52.2f, 10.0f };
    CHECK(isAt(FindSpotInBay(*taiyo, taiyoDoor, taiyoRamp, { 100.5f, 57.0f, 9.0f }, atDoor, {}), { 100.5f, 53.74f, 10.0f }));
    CHECK(isAt(FindSpotInBay(*taiyo, taiyoDoor, taiyoRamp, { 98.1f, 54.8f, 10.0f }, atDoor, {}), { 99.1f, 53.74f, 10.0f }));
    CHECK(isAt(FindSpotInBay(*taiyo, taiyoDoor, taiyoRamp, { 100.5f, 57.0f, 9.0f }, { 100.4f, 53.74f, 10.0f }, {}), { 99.1f, 53.74f, 10.0f }));
    CHECK(isAt(FindSpotInBay(*stroud, stroudDoor, stroudRamp, { -2.0f, 0.5f, -2.0f }, { 1.6f, 0.0f, -1.25f }, {}), { -0.24f, 0.5f, -1.25f }));

    // Five come in one after the other, and none of them ends up in the player or in someone else.
    std::vector<Vec3> others;
    for (const Vec3& pos : { Vec3{ 98.1f, 54.8f, 10.0f }, Vec3{ 101.0f, 60.0f, 8.0f }, Vec3{ 100.0f, 56.0f, 9.0f }, Vec3{ 100.0f, 57.0f, 9.0f },
             Vec3{ 100.0f, 58.0f, 9.0f } }) {
        CHECK(IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, pos));
        const Vec3 spot = FindSpotInBay(*taiyo, taiyoDoor, taiyoRamp, pos, { 100.0f, 51.0f, 10.0f }, others);
        CHECK(!IsOnBayRamp(*taiyo, taiyoDoor, taiyoRamp, spot));
        CHECK(IsInBay(*taiyo, taiyoDoor, taiyoRamp, spot));
        for (const Vec3& other : others) {
            CHECK(std::hypot(spot.x - other.x, spot.y - other.y) > 0.75f);
        }
        others.push_back(spot);
    }

    // Once the ramp rises it takes along whoever is well up on it, and people on the ground walk below it.
    CHECK(IsCarriedByBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 55.5f, 9.6f }));
    CHECK(!IsCarriedByBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 55.5f, 7.8f }));
    CHECK(!IsCarriedByBayRamp(*taiyo, taiyoDoor, taiyoRamp, { 100.0f, 53.0f, 10.0f }));

    // So while it is still down everyone on it is in the way, on its way up those who are well up on it, and before it comes
    // down again those below.
    const auto isInWay = [&](const Vec3& pos, bool isRaising, bool isRampDown) {
        return IsInWayOfBayRamp(*taiyo, taiyoDoor, taiyoRamp, pos, isRaising, isRampDown);
    };
    const Vec3 wellUp{ 100.0f, 55.5f, 9.6f };
    const Vec3 below{ 100.0f, 55.5f, 7.8f };
    const Vec3 inBay{ 100.0f, 53.0f, 10.0f };
    CHECK(isInWay(wellUp, true, true) && isInWay(below, true, true) && !isInWay(inBay, true, true));
    CHECK(isInWay(wellUp, true, false) && !isInWay(below, true, false) && !isInWay(inBay, true, false));
    CHECK(!isInWay(wellUp, false, false) && isInWay(below, false, false) && !isInWay(inBay, false, false));

    // The ladder bays share one hatch, so the ramp tells them apart. Each is given as in the game's data, from its hatch.
    struct LadderBay
    {
        std::uint32_t ramp;
        Vec3          hatchPos;
        Vec3          rampPos;
        Vec3          rampEnd;
    };
    constexpr std::array kLadderBays{
        LadderBay{ 0x00064DFFu, { 0.0f, -4.0f, -1.25f }, { 0.01f, -0.08f, -1.25f }, { 0.0f, 6.62f, -3.43f } },  // Nova NG-6
        LadderBay{ 0x00064DFFu, { 0.0f, -4.0f, -1.25f }, { 0.0f, 0.0f, -1.25f }, { 0.0f, 6.70f, -3.43f } },     // and on a ship
        LadderBay{ 0x001437C5u, { 0.0f, -4.0f, -1.30f }, {}, { 0.0f, 8.30f, -3.50f } },                         // Deimos fore
        LadderBay{ 0x001437C5u, { 0.0f, 4.0f, -1.30f }, {}, { 0.0f, -8.30f, -3.50f } },                         // Deimos aft
        LadderBay{ 0x00064ECEu, { 0.0f, -4.0f, -1.80f }, {}, { 2.75f, 7.65f, -3.30f } }                         // Hope 4
    };
    for (const auto& [ramp, hatchPos, rampPos, rampEnd] : kLadderBays) {
        const auto* const spec = FindBayRampSpec(kFormIdOutsideHatch, hatchPos, ramp, rampPos);
        CHECK(spec && IsBayRamp(ramp) && !FindBayRampSpec(kTaiyoDoor, hatchPos, ramp, rampPos));
        if (!spec) {
            continue;
        }
        // Whoever can reach the hatch is not on the ramp, and whoever is at its very end is.
        const float outward = rampPos.y > hatchPos.y ? 1.0f : -1.0f;
        CHECK(!IsOnBayRamp(*spec, hatchPos, rampPos, { 0.0f, hatchPos.y + outward * 2.6f, hatchPos.z }));
        CHECK(IsOnBayRamp(*spec, hatchPos, rampPos, rampEnd));
        CHECK(!IsOnBayRamp(*spec, hatchPos, rampPos, { rampEnd.x, rampEnd.y + outward * 1.5f, rampEnd.z }));
        const Vec3 spot = FindSpotInBay(*spec, hatchPos, rampPos, rampEnd, hatchPos, {});
        CHECK(!IsOnBayRamp(*spec, hatchPos, rampPos, spot));
        CHECK(IsInBay(*spec, hatchPos, rampPos, spot));
        CHECK(IsInBay(*spec, hatchPos, rampPos, { 0.0f, hatchPos.y - outward * 1.5f, hatchPos.z }));  // behind the ladder
        CHECK(!IsInBay(*spec, hatchPos, rampPos, rampEnd));
        CHECK(std::hypot(spot.x - hatchPos.x, spot.y - hatchPos.y) > 1.2f);  // not below the hatch
    }

    CHECK(!ShouldShutBehindPlayer(true, true, 1000.0));
    CHECK(ShouldShutBehindPlayer(true, true, 1300.0));
    CHECK(!ShouldShutBehindPlayer(true, false, 1300.0));
    CHECK(ShouldShutBehindPlayer(true, false, 4000.0));
    CHECK(!ShouldShutBehindPlayer(false, true, 60000.0));
}
