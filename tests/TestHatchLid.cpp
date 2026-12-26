#include "HatchLid.h"
#include "HatchPolicy.h"
#include "TestHarness.h"

#include <algorithm>
#include <cmath>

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

    // Where a point of a piece ends up in the hatch, by the way of a place within it.
    Vec3 Through(const LidPlace& place, const Vec3& v)
    {
        const auto& [x, y, z] = place.axes;
        return {
            v.x * x.x + v.y * y.x + v.z * z.x + place.pos.x,
            v.x * x.y + v.y * y.y + v.z * z.y + place.pos.y,
            v.x * x.z + v.y * y.z + v.z * z.z + place.pos.z
        };
    }

    float Distance(const Vec3& a, const Vec3& b)
    {
        return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
    }

    LidPlace TurnedAboutZ(float rad, const Vec3& pos)
    {
        const float c = std::cos(rad);
        const float s = std::sin(rad);
        return { .axes = { { { c, -s, 0.0f }, { s, c, 0.0f }, { 0.0f, 0.0f, 1.0f } } }, .pos = pos };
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

void TestHatchLidPlacement()
{
    // Shut means exactly where the model has it.
    for (const bool isLatch : { false, true }) {
        const auto shut = PlaceLidPiece(LidPlace{}, HatchLidPose{}, std::nullopt, isLatch);
        CHECK(shut.pos.x == 0.0f && shut.pos.y == 0.0f && shut.pos.z == 0.0f);
        CHECK(shut.axes[0].x == 1.0f && shut.axes[1].y == 1.0f && shut.axes[2].z == 1.0f);
        CHECK(shut.axes[0].y == 0.0f && shut.axes[1].x == 0.0f);
    }

    // A sliding lid goes straight away from the ladder, and only its latch turns.
    {
        const HatchLidPose pose{ .slideMeters = 0.8f, .latchRad = 1.0f };
        const auto         lid = PlaceLidPiece(LidPlace{}, pose, std::nullopt, false);
        CHECK(lid.pos.x == 0.0f && lid.pos.y == -0.8f && lid.pos.z == 0.0f);
        CHECK(lid.axes[0].x == 1.0f && lid.axes[1].y == 1.0f);
        const auto latch = PlaceLidPiece(LidPlace{}, pose, std::nullopt, true);
        CHECK(latch.pos.y == -0.8f);
        CHECK(Near(latch.axes[0].x, std::cos(1.0f)) && Near(latch.axes[0].y, -std::sin(1.0f)));  // clockwise from above
    }

    // The game's clip has turned the latch by now. It still slides along with the lid and not off to one side.
    {
        const auto node = TurnedAboutZ(1.2f, { -0.2f, -0.07f, -0.08f });
        const auto piece = PlaceLidPiece(node, { .slideMeters = 1.1f }, std::nullopt, true);
        const Vec3 handle{ -0.03f, 0.05f, 0.01f };
        const Vec3 before = Through(node, handle);
        const Vec3 after = Through(node, Through(piece, handle));
        CHECK(Distance(after, { before.x, before.y - 1.1f, before.z }) < 1.0e-5f);
    }

    // The hinged lid swings up as one piece, whichever way the clip has turned the node a piece hangs from.
    const Vec3 hinge = *kDockingCeilingHatchParts.hinge;
    const auto lidNode = LidPlace{ .pos = { 0.0f, 0.0f, 2.461f } };
    const auto handleNode = TurnedAboutZ(0.28f, { -0.54f, -0.54f, 2.42f });
    const auto swing = [&](const LidPlace& node, const Vec3& inHatch, float slideMeters) {
        const Vec3 off{ inHatch.x - node.pos.x, inHatch.y - node.pos.y, inHatch.z - node.pos.z };
        const auto& [x, y, z] = node.axes;
        const Vec3 local{
            off.x * x.x + off.y * x.y + off.z * x.z,
            off.x * y.x + off.y * y.y + off.z * y.z,
            off.x * z.x + off.y * z.y + off.z * z.z
        };
        return Through(node, Through(PlaceLidPiece(node, { .slideMeters = slideMeters }, hinge, false), local));
    };
    const Vec3 freeEnd{ 0.3f, -0.78f, 2.35f };
    float      height = freeEnd.z;
    for (float slide = 0.0f; slide <= 1.57f; slide += 0.05f) {
        CHECK(Distance(swing(lidNode, { 0.5f, hinge.y, hinge.z }, slide), { 0.5f, hinge.y, hinge.z }) < 1.0e-5f);
        const Vec3 now = swing(lidNode, freeEnd, slide);
        CHECK(now.x == freeEnd.x);
        CHECK(now.z >= height);  // never down into the room
        height = now.z;
        CHECK(Distance(now, swing(handleNode, freeEnd, slide)) < 1.0e-5f);
        CHECK(swing(lidNode, { 0.0f, 0.5f, 2.35f }, slide).z >= 2.35f);
    }
    CHECK(height > 3.9f);
    // Open, it stands beside the hole and not in it.
    CHECK(swing(lidNode, freeEnd, 1.57f).y > 0.6f);
    CHECK(swing(lidNode, { 0.0f, 0.0f, 2.35f }, 1.57f).y > 0.6f);
}

void TestHatchDeparture()
{
    using Step = HatchDeparture::Step;
    struct Trip
    {
        float switchedSec{ -1.0f };
        float gaveUpSec{ -1.0f };
        float slidMeters{ 0.0f };  // at the switch
    };
    const auto travel = [](HatchDeparture& hatch, float gameReadySec, float forSec = 10.0f) {
        Trip trip;
        for (float sec = 0.0f; sec < forSec; sec += kFrameSec) {
            if (sec >= gameReadySec) {
                hatch.SetGameReady();
            }
            const auto step = hatch.Advance(kFrameSec);
            if (step == Step::kSwitch) {
                CHECK(trip.switchedSec < 0.0f);  // once only
                trip.switchedSec = sec;
                trip.slidMeters = hatch.Lid().Pose().slideMeters;
            } else if (step == Step::kGiveUp) {
                trip.gaveUpSec = sec;
                break;
            }
        }
        return trip;
    };

    // The game is ready after about half a second, and the lid is out of the way half a second later.
    {
        HatchDeparture hatch{ HatchLidMotion{} };
        CHECK(!hatch.IsSwitching());
        const auto trip = travel(hatch, 0.5f, 2.0f);
        CHECK(Near(trip.switchedSec, 0.98f, 0.06f));
        CHECK(trip.slidMeters >= 1.45f);
        CHECK(hatch.IsSwitching());
        CHECK(trip.gaveUpSec < 0.0f);
    }

    // However late the game is, the lid stays open for it.
    {
        HatchDeparture hatch{ HatchLidMotion{} };
        const auto     trip = travel(hatch, 2.0f, 2.5f);
        CHECK(Near(trip.switchedSec, 2.0f, 0.03f));
        CHECK(hatch.Lid().IsOpen());
    }

    // Neither a game that never comes back nor a switch that never happens leaves the hatch open for good.
    {
        HatchDeparture hatch{ HatchLidMotion{} };
        const auto     trip = travel(hatch, 100.0f);
        CHECK(trip.switchedSec < 0.0f);
        CHECK(Near(trip.gaveUpSec, 3.0f, 0.05f));
        HatchDeparture stuck{ HatchLidMotion{} };
        const auto     stuckTrip = travel(stuck, 0.5f);
        CHECK(stuckTrip.switchedSec > 0.0f);
        CHECK(Near(stuckTrip.gaveUpSec - stuckTrip.switchedSec, 3.0f, 0.05f));
    }

    // Somebody on the ladder has all the time they want. The switch comes as soon as they are up, or after they were refused.
    {
        HatchDeparture hatch{ HatchLidMotion{} };
        hatch.SetClimbing(true);
        const auto climbing = travel(hatch, 0.5f);
        CHECK(climbing.switchedSec < 0.0f && climbing.gaveUpSec < 0.0f);
        CHECK(hatch.Lid().IsOpen());
        hatch.SetClimbing(false);
        CHECK(hatch.Advance(kFrameSec) == Step::kSwitch);

        HatchDeparture refused{ HatchLidMotion{} };
        refused.SetClimbing(true);
        (void)travel(refused, 0.0f, 0.5f);
        refused.SetClimbing(false);
        CHECK(Near(travel(refused, 0.0f, 2.0f).switchedSec, 0.48f, 0.06f));  // once the lid is out of the way
    }

    // Back through a hatch that is still closing: the lid turns around where it is.
    {
        HatchLidMotion closing;
        closing.Open();
        (void)Play(closing);
        closing.Close();
        (void)Play(closing, 0.4f);
        const float    slid = closing.Pose().slideMeters;
        HatchDeparture hatch{ closing };
        CHECK(slid > 0.3f && hatch.Lid().Pose().slideMeters == slid);
        CHECK(hatch.Lid().IsOpening());
        CHECK(travel(hatch, 0.5f, 2.0f).switchedSec < 0.9f);
    }
}
