#include "HatchMath.h"
#include "LadderApproach.h"
#include "TestHarness.h"

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace OSF::Seamless;
using namespace OSF::Seamless::Tests;

namespace
{
    using State = WayAroundLadder::State;

    constexpr float  kPi = std::numbers::pi_v<float>;
    constexpr double kFrameMs = 20.0;
    constexpr double kAnyMs = 1000.0;

    // Where the walls are, to the right of the ladder.
    struct Room
    {
        float left{ -2.0f };
        float right{ 2.0f };
    };

    struct Walk
    {
        State state{ State::kUnderWay };
        double ms{ 0.0 };
        float  right{ 0.0f };
        float  ahead{ 0.0f };
        float  viewHeading{ 0.0f };
        float  radiansTurned{ 0.0f };  // both ways together
        bool   hasStopped{ false };    // after they had set out
        bool   isClear{ true };        // of the ladder, all the way
    };

    // The player as the game moves them: they pick up speed and lose it again, and slide along whatever is in the way.
    Walk WalkAround(float right, float ahead, float viewOff, float metersPerSec, const Room& room = {}, float ladderYaw = 0.7f)
    {
        constexpr float kFrameSec = static_cast<float>(kFrameMs / 1000.0);
        constexpr float kPlayerMeters = 0.35f;
        const Vec3      ladder{ 12.0f, -30.0f, 4.0f };
        const float     halfWidth = kLadderHalfWidthMeters + kPlayerMeters;
        const float     nearest = kLadderNearestMeters - kPlayerMeters;
        const float     farthest = kLadderFarthestMeters + kPlayerMeters;
        Walk            walk{ .right = right, .ahead = ahead, .viewHeading = viewOff };
        WayAroundLadder way;
        float           speedRight = 0.0f;
        float           speedAhead = 0.0f;
        bool            hasSetOut = false;
        while (walk.state == State::kUnderWay && walk.ms < 10000.0) {
            const Vec3 pos = PlaceFrom(ladder, ladderYaw, { walk.right, walk.ahead, 0.0f });
            const auto step = way.Advance(ladder, ladderYaw, pos, WrapAnglePi(walk.viewHeading + ladderYaw), kAnyMs + walk.ms);
            walk.state = step.state;
            walk.viewHeading += step.turnRadians;
            walk.radiansTurned += std::fabs(step.turnRadians);
            walk.hasStopped = walk.hasStopped || (hasSetOut && !step.shouldWalk && step.state == State::kUnderWay);
            hasSetOut = hasSetOut || step.shouldWalk;
            const float wanted = step.shouldWalk ? metersPerSec : 0.0f;
            speedRight += (wanted * std::sin(walk.viewHeading) - speedRight) * 0.15f;
            speedAhead += (wanted * std::cos(walk.viewHeading) - speedAhead) * 0.15f;
            const float nextRight = std::clamp(walk.right + speedRight * kFrameSec, room.left + kPlayerMeters, room.right - kPlayerMeters);
            const auto  isInLadder = [&](float r, float a) { return std::fabs(r) < halfWidth && a > nearest && a < farthest; };
            if (!isInLadder(nextRight, walk.ahead)) {
                walk.right = nextRight;
            }
            if (const float nextAhead = walk.ahead + speedAhead * kFrameSec; !isInLadder(walk.right, nextAhead)) {
                walk.ahead = nextAhead;
            }
            walk.isClear = walk.isClear && !isInLadder(walk.right, walk.ahead);
            walk.ms += kFrameMs;
        }
        return walk;
    }
}

void TestLadderApproach()
{
    // From 2.3 m away they walk until they are close.
    {
        LadderApproach approach;
        float          metersAway = 2.3f;
        double         ms = 1000.0;
        for (; approach.ShouldWalk(metersAway, 0.1f, ms); ms += 20.0) {
            metersAway -= 0.06f;
        }
        CHECK(metersAway <= 1.2f && metersAway > 1.1f);
        CHECK(!approach.ShouldWalk(2.0f, 0.0f, ms));  // and not again
    }
    // Not from close by, and not when the ladder is somewhere else than ahead.
    CHECK(!LadderApproach{}.ShouldWalk(1.0f, 0.0f, 1000.0));
    CHECK(!LadderApproach{}.ShouldWalk(2.0f, -1.0f, 1000.0));
    // Whoever cannot get there does not wait for it long, nor does somebody very slow.
    for (const float metersPerFrame : { 0.0f, 0.005f }) {
        LadderApproach approach;
        float          metersAway = 2.3f;
        double         ms = 1000.0;
        for (; approach.ShouldWalk(metersAway, 0.0f, ms); ms += 20.0) {
            metersAway -= metersPerFrame;
        }
        CHECK(ms - 1000.0 < 950.0 && metersAway > 1.2f);
    }

    // From behind the ladder they get to its front, whichever way they look and whether they run or walk, and are then beside
    // the place where the game starts a climb on that side.
    for (const float right : { -1.8f, -1.0f, -0.4f, 0.0f, 0.3f, 0.9f, 1.6f }) {
        for (const float ahead : { 0.6f, 1.5f, 2.2f, 3.4f }) {
            if (std::fabs(right) < 0.86f && ahead < 1.5f) {
                continue;  // that is within the ladder
            }
            for (const float view : { kPi, 0.6f * kPi, 1.4f * kPi, 0.0f }) {
                for (const float metersPerSec : { 1.5f, 4.0f }) {
                    const auto walk = WalkAround(right, ahead, view, metersPerSec);
                    CHECK(walk.state == State::kInFront && walk.isClear);
                    CHECK(walk.ms < (view == 0.0f ? 3600.0 : 3000.0));  // 0 looks away from it
                    CHECK(std::hypot(std::fabs(walk.right) - 1.0f, walk.ahead) < 1.2f);
                    CHECK(right == 0.0f || walk.right * right > 0.0f);
                }
            }
        }
    }
    // Facing the back of the ladder, they go around it in one movement.
    for (const float ahead : { 2.2f, 2.4f, 2.8f }) {
        const auto walk = WalkAround(0.0f, ahead, kPi, 4.0f);
        CHECK(!walk.hasStopped && walk.ms < 1300.0 && walk.radiansTurned < 2.0f);
    }
    // Where there is no way through on their side, they take the other one.
    const auto otherSide = WalkAround(0.3f, 1.8f, kPi, 4.0f, Room{ .right = 0.9f });
    CHECK(otherSide.state == State::kInFront && otherSide.right < 0.0f && otherSide.ms < 3500.0);
    // Without any way through this ends soon, and so it does for somebody who hardly moves.
    const auto nowhere = WalkAround(0.0f, 1.8f, kPi, 4.0f, Room{ .left = -0.9f, .right = 0.9f });
    CHECK(nowhere.state == State::kBlocked && nowhere.ms < 3500.0);
    CHECK(WalkAround(0.0f, 2.5f, kPi, 0.0f).ms < 1700.0);
    CHECK(WalkAround(0.0f, 3.5f, kPi, 0.3f).ms < 4100.0);

    // Whoever is in front already neither walks nor turns, and keeps their view for the climb.
    {
        WayAroundLadder way;
        const auto      step = way.Advance({}, 0.0f, Vec3{ 0.4f, 0.1f, 0.0f }, 2.0f, kAnyMs);
        CHECK(step.state == State::kInFront && !step.shouldWalk && step.turnRadians == 0.0f);
        CHECK(!way.FindClimbHeading(0.0f));
    }
    // The others see the climb from behind. Their view goes on turning the way they came round.
    for (const float side : { -1.0f, 1.0f }) {
        for (const float yaw : { 0.0f, 2.0f, 5.5f }) {
            WayAroundLadder way;
            (void)way.Advance({}, yaw, PlaceFrom({}, yaw, { side, 2.0f, 0.0f }), yaw + kPi, kAnyMs);
            const auto heading = way.FindClimbHeading(yaw);
            CHECK(heading && Near(WrapAnglePi(*heading - yaw), -side * kPi / 4.0f));
            CHECK(heading && Near(WrapAnglePi(*heading - (yaw + kPi)), side * 0.75f * kPi));
        }
    }

    // A view gets there within a second and hardly past it, also when a frame takes very long.
    for (const float off : { -2.4f, -0.3f, 0.05f, 1.2f, 2.4f }) {
        ViewTurn turn;
        float    left = off;
        float    farthestPast = 0.0f;
        double   ms = kAnyMs;
        for (int frame = 0; ms < kAnyMs + 1600.0; ++frame) {
            ms += frame == 20 ? 400.0 : kFrameMs;
            left -= turn.Advance(left, ms);
            farthestPast = std::max(farthestPast, off > 0.0f ? -left : left);
        }
        CHECK(std::fabs(left) < 0.05f);
        CHECK(farthestPast < 0.08f);
    }
}
