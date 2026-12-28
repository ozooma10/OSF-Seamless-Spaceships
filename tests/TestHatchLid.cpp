#include "HatchLid.h"
#include "TestHarness.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

using namespace OSF::Seamless;
using OSF::Seamless::Tests::Near;

namespace
{
    constexpr float kFrameSec = 1.0f / 60.0f;
    constexpr float kLidWidth = 1.55f;

    struct Run
    {
        float sec{ 0.0f };
        float fastest{ 0.0f };
        float biggestJolt{ 0.0f };  // change of speed between two frames
        float lowest{ 0.0f };
        float highest{ 0.0f };
    };

    // Plays the motion until the lid rests, or for this long.
    Run Play(HatchLidMotion& lid, float forSec = 5.0f, float speed = 0.0f)
    {
        Run run{ .lowest = lid.Pose().slideMeters, .highest = lid.Pose().slideMeters };
        while (lid.IsMoving() && run.sec < forSec - 0.5f * kFrameSec) {
            const float before = lid.Pose().slideMeters;
            lid.Advance(kFrameSec);
            const float now = (lid.Pose().slideMeters - before) / kFrameSec;
            run.biggestJolt = (std::max)(run.biggestJolt, std::fabs(now - speed));
            run.fastest = (std::max)(run.fastest, std::fabs(now));
            run.lowest = (std::min)(run.lowest, lid.Pose().slideMeters);
            run.highest = (std::max)(run.highest, lid.Pose().slideMeters);
            run.sec += kFrameSec;
            speed = now;
        }
        return run;
    }
}

void TestHatchLidMotion()
{
    // At rest it is shut.
    {
        HatchLidMotion lid;
        CHECK(lid.IsClosed());
        CHECK(!lid.IsOpen());
        CHECK(lid.Pose().slideMeters == 0.0f && lid.Pose().latchRad == 0.0f);
        CHECK(!lid.WillBeOpenBy(0.1f, 10.0f));
    }

    // Opening turns the latch before the lid goes anywhere, and ends clear of the hole.
    {
        HatchLidMotion lid;
        lid.Open();
        CHECK(lid.IsMoving() && lid.IsOpening());
        (void)Play(lid, 0.15f);
        CHECK(lid.Pose().latchRad > 0.2f);
        CHECK(lid.Pose().slideMeters < 0.005f);
        const auto rest = Play(lid);
        CHECK(Near(0.15f + rest.sec, 1.10f, 0.03f));
        CHECK(lid.IsOpen() && !lid.IsMoving());
        CHECK(lid.OpenShare() == 1.0f);
        CHECK(lid.Pose().slideMeters > kLidWidth);
        CHECK(Near(lid.Pose().latchRad, 80.0f * 3.14159265f / 180.0f));
        CHECK(rest.fastest < 4.0f);
        CHECK(rest.biggestJolt < 0.35f);
    }

    // Closing brings back exactly the pose the model came with.
    {
        HatchLidMotion lid;
        lid.Open();
        (void)Play(lid);
        lid.Close();
        CHECK(!lid.IsOpen() && !lid.IsOpening());
        (void)Play(lid, 0.70f);
        CHECK(lid.Pose().slideMeters < 0.1f);
        CHECK(Near(lid.Pose().latchRad, 80.0f * 3.14159265f / 180.0f));  // it locks once the lid is home
        (void)Play(lid);
        CHECK(lid.IsClosed());
        CHECK(lid.Pose().slideMeters == 0.0f && lid.Pose().latchRad == 0.0f);
    }

    // The second lid follows after its delay.
    {
        HatchLidMotion lid;
        lid.Open(0.15f);
        (void)Play(lid, 0.14f);
        CHECK(lid.IsMoving());
        CHECK(lid.Pose().slideMeters == 0.0f && lid.Pose().latchRad == 0.0f);
        CHECK(Near(0.14f + Play(lid).sec, 1.25f, 0.03f));
    }

    // Asking twice changes nothing.
    {
        HatchLidMotion lid;
        lid.Open();
        (void)Play(lid, 0.6f);
        const float slid = lid.Pose().slideMeters;
        lid.Open(0.15f);
        CHECK(lid.Pose().slideMeters == slid);
        CHECK(Near(0.6f + Play(lid).sec, 1.10f, 0.03f));
        lid.Open();
        CHECK(lid.IsOpen());
    }

    // Turning back halfway never leaves the rails or jolts, except that a nearly closed lid can touch its seat first.
    for (float turnSec = 0.05f; turnSec < 1.1f; turnSec += 0.05f) {
        HatchLidMotion lid;
        lid.Open();
        (void)Play(lid);
        lid.Close();
        (void)Play(lid, turnSec);
        const float before = lid.Pose().slideMeters;
        lid.Advance(kFrameSec);
        const float speed = (lid.Pose().slideMeters - before) / kFrameSec;
        lid.Open(0.15f);
        const auto back = Play(lid, 5.0f, speed);
        CHECK(lid.IsOpen());
        CHECK(lid.Pose().slideMeters > kLidWidth);
        CHECK(back.lowest >= 0.0f && back.highest <= 1.58f);
        CHECK(back.biggestJolt < (back.lowest > 0.0f ? 0.5f : 1.2f));
    }

    // The player steps in after about half a second, so that the lid is out from under their feet when they get there.
    {
        HatchLidMotion lid;
        lid.Open();
        float waited = 0.0f;
        while (!lid.WillBeOpenBy(1.03f, 0.27f) && waited < 2.0f) {
            lid.Advance(kFrameSec);
            waited += kFrameSec;
        }
        CHECK(Near(waited, 0.5f, 0.04f));
        (void)Play(lid, 0.27f);
        CHECK(lid.Pose().slideMeters >= 1.03f);
        (void)Play(lid);
        CHECK(lid.WillBeOpenBy(1.03f, 0.0f));
        lid.Close();
        CHECK(!lid.WillBeOpenBy(1.03f, 0.0f));
    }

    // A stalled or broken clock leaves it where it is.
    {
        HatchLidMotion lid;
        lid.Open();
        (void)Play(lid, 0.5f);
        const float slid = lid.Pose().slideMeters;
        lid.Advance(0.0f);
        lid.Advance(-1.0f);
        lid.Advance(NAN);
        CHECK(lid.Pose().slideMeters == slid);
    }
}

// The lid of the Hope 4 hangs 22 cm below the ceiling around it, and must never be seen beside its hatch.
void TestRisingHatchLid()
{
    constexpr float kRise = 0.267f;
    constexpr float kAboveCeiling = 0.262f;
    constexpr float kRoomToTheSide = 0.013f;

    float      sec = 0.0f;
    const auto play = [&](HatchLidMotion& lid, float forSec) {
        for (const float endSec = sec + forSec; lid.IsMoving() && sec < endSec; sec += kFrameSec) {
            const auto before = lid.Pose();
            lid.Advance(kFrameSec);
            const auto& now = lid.Pose();
            CHECK(now.slideMeters <= kRoomToTheSide || now.riseMeters >= kAboveCeiling);
            CHECK(now.riseMeters >= 0.0f && now.riseMeters <= kRise);
            CHECK(std::fabs(now.riseMeters - before.riseMeters) / kFrameSec < 2.0f);
        }
    };

    // It opens nearly as fast as the others do, and comes back to exactly where the model has it.
    HatchLidMotion lid{ kRise };
    CHECK(lid.Rises() && !HatchLidMotion{}.Rises());
    lid.Open();
    play(lid, 5.0f);
    CHECK(lid.IsOpen() && lid.OpenShare() == 1.0f && Near(lid.Pose().riseMeters, kRise));
    CHECK(Near(sec, 1.22f, 0.03f));
    sec = 0.0f;
    lid.Close();
    play(lid, 5.0f);
    CHECK(lid.IsClosed());
    CHECK(lid.Pose().slideMeters == 0.0f && lid.Pose().riseMeters == 0.0f && lid.Pose().latchRad == 0.0f);
    CHECK(Near(sec, 1.34f, 0.03f));

    // Nor when it turns back anywhere on its way.
    for (float turnSec = 0.0f; turnSec < 1.4f; turnSec += 0.03f) {
        HatchLidMotion opening{ kRise };
        opening.Open();
        play(opening, turnSec);
        opening.Close();
        play(opening, 5.0f);
        CHECK(opening.IsClosed() && opening.Pose().slideMeters == 0.0f && opening.Pose().riseMeters == 0.0f);

        opening.Open();
        play(opening, 5.0f);
        opening.Close();
        play(opening, turnSec);
        opening.Open();
        play(opening, 5.0f);
        CHECK(opening.IsOpen() && Near(opening.OpenShare(), 1.0f) && Near(opening.Pose().riseMeters, kRise));
    }
}

void TestHatchLidPlacement()
{
    // Shut means exactly where the model has it.
    for (const bool isLatch : { false, true }) {
        const auto shut = PlaceLidPiece({}, isLatch);
        CHECK(shut.pos.x == 0.0f && shut.pos.y == 0.0f && shut.pos.z == 0.0f);
        CHECK(shut.axes[0].x == 1.0f && shut.axes[1].y == 1.0f && shut.axes[2].z == 1.0f);
        CHECK(shut.axes[0].y == 0.0f && shut.axes[1].x == 0.0f);
    }

    // A sliding lid goes straight away from the ladder, and only its latch turns.
    {
        const HatchLidPose pose{ .slideMeters = 0.8f, .latchRad = 1.0f };
        const auto         lid = PlaceLidPiece(pose, false);
        CHECK(lid.pos.x == 0.0f && lid.pos.y == -0.8f && lid.pos.z == 0.0f);
        CHECK(lid.axes[0].x == 1.0f && lid.axes[1].y == 1.0f);
        CHECK(PlaceLidPiece({ .riseMeters = 0.2f }, false).pos.z == 0.2f);
        const auto latch = PlaceLidPiece(pose, true);
        CHECK(latch.pos.y == -0.8f);
        CHECK(Near(latch.axes[0].x, std::cos(1.0f)) && Near(latch.axes[0].y, -std::sin(1.0f)));  // clockwise from above
    }
}
