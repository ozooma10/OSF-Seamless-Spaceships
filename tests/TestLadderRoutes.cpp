#include "LadderRoutes.h"
#include "TestHarness.h"

#include <iterator>

using namespace OSF::Seamless;
using namespace OSF::Seamless::Tests;

namespace
{
    // What Starfield.esm stores for ShipLadder2x 001C4EAB, which is turned by 270 degrees.
    constexpr Vec3  kLadderPos{ 25.0f, 122.8f, 9.05f };
    constexpr float kLadderYaw = 4.712389f;
    constexpr float kLadderHeight = 3.5f;

    struct StoredRoute
    {
        std::uint32_t traversalFormId;
        float         startY, startZ, endY, endZ;
        float         startHeading, endHeading;
    };
    constexpr StoredRoute kStored[]{
        { 0x1BD0Fu, 122.8f, 9.05f, 121.8f, 12.55f, 4.7109f, 9.4219f },
        { 0x1BD03u, 121.8f, 12.55f, 122.8f, 9.05f, 6.2812f, 7.8555f },
        { 0x1BD0Eu, 122.8f, 9.05f, 123.8f, 12.55f, 4.7109f, 6.2812f },
        { 0x1BD0Au, 123.8f, 12.55f, 122.8f, 9.05f, 9.4219f, 7.8555f },
        { 0x1BCFFu, 121.8f, 9.05f, 121.8f, 12.55f, 6.2812f, 9.4219f },
        { 0x1BD01u, 121.8f, 9.05f, 123.8f, 12.55f, 6.2812f, 6.2812f },
        { 0x1BD00u, 121.8f, 12.55f, 121.8f, 9.05f, 6.2812f, 9.4219f },
        { 0x1BD02u, 121.8f, 12.55f, 123.8f, 9.05f, 6.2812f, 6.2812f },
        { 0x1BD07u, 123.8f, 9.05f, 121.8f, 12.55f, 9.4219f, 9.4219f },
        { 0x1BD06u, 123.8f, 9.05f, 123.8f, 12.55f, 9.4219f, 6.2812f },
        { 0x1BD09u, 123.8f, 12.55f, 121.8f, 9.05f, 9.4219f, 9.4219f },
        { 0x1BD08u, 123.8f, 12.55f, 123.8f, 9.05f, 9.4219f, 6.2812f },
    };

    bool IsSameHeading(float a, float b) { return Near(WrapAnglePi(a - b), 0.0f, 0.005f); }
}

void TestLadderRoutes()
{
    const auto routes = BuildLadderRoutes(kLadderPos, kLadderYaw, kLadderHeight);
    CHECK(routes.size() == std::size(kStored));
    for (std::size_t i = 0; i < routes.size(); ++i) {
        const auto& route = routes[i];
        const auto& stored = kStored[i];
        CHECK(route.traversalFormId == stored.traversalFormId);
        CHECK(Near(route.start.x, kLadderPos.x) && Near(route.start.y, stored.startY) && Near(route.start.z, stored.startZ));
        CHECK(Near(route.end.x, kLadderPos.x) && Near(route.end.y, stored.endY) && Near(route.end.z, stored.endZ));
        CHECK(IsSameHeading(route.startHeading, stored.startHeading));
        CHECK(IsSameHeading(route.endHeading, stored.endHeading));
    }

    // The shafts of the Nova, the Deimos and the Hope 4, as measured in the game.
    CHECK(Near(ComputeLadderHeight(3.4997f), 3.5f));
    CHECK(Near(ComputeLadderHeight(3.55f), 3.5f));
    CHECK(Near(ComputeLadderHeight(4.05f), 4.0f));
    CHECK(Near(BuildBayLadder(3.55f).height, 3.5f));
    CHECK(!(BuildBayLadder(4.05f).height >= BuildBayLadder(4.05f).leaveMeters));  // climbed to the end
    const auto higher = BuildLadderRoutes(kLadderPos, kLadderYaw, 4.0f);
    CHECK(Near(higher[0].start.z, 9.05f) && Near(higher[0].end.y, 121.8f) && Near(higher[0].end.z, 13.05f));
    CHECK(Near(higher[1].start.z, 13.05f) && Near(higher[1].end.z, 9.05f));
    CHECK(Near(ComputeTopStart(kLadderPos, kLadderYaw, 4.0f, Vec3{ 25.9f, 122.3f, 40.0f }).z, 13.05f));

    // Up from the foot, then half a meter on the way the climb started facing, which is towards -X here.
    const auto up = ComputeLadderExit(routes[0], Vec3{ 0.0f, 1.0f, 0.0f }, 0.5f);
    CHECK(Near(up.x, 24.5f) && Near(up.y, 121.8f) && Near(up.z, 12.65f));
    const auto down = ComputeLadderExit(routes[1], Vec3{}, 0.0f);
    CHECK(Near(down.x, 25.0f) && Near(down.y, 122.8f) && Near(down.z, 8.95f));

    // Climbs down start at 121.8 and 123.8. Whoever stands near one of them stays where they are.
    const auto near = ComputeTopStart(kLadderPos, kLadderYaw, kLadderHeight, Vec3{ 25.9f, 122.3f, 40.0f });
    CHECK(Near(near.x, 25.9f) && Near(near.y, 122.3f) && Near(near.z, 12.55f));
    const auto far = ComputeTopStart(kLadderPos, kLadderYaw, kLadderHeight, Vec3{ 25.0f, 127.8f, 12.55f });
    CHECK(Near(far.x, 25.0f) && Near(far.y, 125.6f) && Near(far.z, 12.55f));

    // Up: onto the rungs, off to the side, and down two centimeters once the climb lets go.
    LadderClimbTrack climbUp{ kLadderHeight };
    for (const Vec3 at : { Vec3{ 0.0f, 0.95f, 0.0f }, Vec3{}, Vec3{ 0.0f, 0.0f, 3.5f }, Vec3{ 0.0f, 0.65f, 3.5f }, Vec3{ 0.0f, 1.0f, 3.5f } }) {
        CHECK(!climbUp.HasSteppedOffAtTop(at));
    }
    CHECK(climbUp.HasSteppedOffAtTop(Vec3{ 0.0f, 1.0f, 3.48f }));
    CHECK(Near(climbUp.GetHighest(), 3.5f));

    // Higher up on a higher ladder.
    LadderClimbTrack climbHigher{ 4.0f };
    for (const Vec3 at : { Vec3{}, Vec3{ 0.0f, 0.0f, 3.5f }, Vec3{ 0.0f, 1.0f, 3.5f }, Vec3{ 0.0f, 1.0f, 3.48f }, Vec3{}, Vec3{ 0.0f, 1.0f, 4.0f } }) {
        CHECK(!climbHigher.HasSteppedOffAtTop(at));
    }
    CHECK(climbHigher.HasSteppedOffAtTop(Vec3{ 0.0f, 1.0f, 3.98f }));

    // Down: it starts where a climb up ends, and they sink a little before the game takes hold of them.
    LadderClimbTrack climbDown{ kLadderHeight };
    for (const Vec3 at : { Vec3{ 0.0f, 1.6f, 3.5f }, Vec3{ 0.0f, 1.0f, 3.45f }, Vec3{ 0.0f, 0.1f, 3.5f }, Vec3{ 0.0f, 0.0f, 1.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }) {
        CHECK(!climbDown.HasSteppedOffAtTop(at));
    }
    // Turning round on the way leads back into the ship, and starting out higher up does not make that come early.
    LadderClimbTrack back{ kLadderHeight };
    for (const Vec3 at : { Vec3{ 0.0f, 1.0f, 3.56f }, Vec3{ 0.0f, 0.0f, 2.0f }, Vec3{ 0.0f, 0.0f, 3.5f }, Vec3{ 0.0f, 0.9f, 3.5f } }) {
        CHECK(!back.HasSteppedOffAtTop(at));
    }
    CHECK(back.HasSteppedOffAtTop(Vec3{ 0.0f, 1.0f, 3.48f }));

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
}
