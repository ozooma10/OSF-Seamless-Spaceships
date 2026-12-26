#include "HatchMath.h"
#include "TestHarness.h"

#include <cmath>
#include <numbers>

using namespace OSF::Seamless;
using OSF::Seamless::Tests::Near;

namespace
{
    constexpr float kHalfPi = std::numbers::pi_v<float> / 2.0f;
    constexpr float kEyeMeters = 1.65f;

    bool IsNear(Vec3 a, Vec3 b, float eps = 1e-3f)
    {
        return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
    }

    // A Deimos 120LD Fore on Jemison, as measured in the game. The ship stands at -164.21.
    constexpr float      kShipZ = -164.21f;
    constexpr HatchPlace kOutside{ .pos = { -917.0f, 1615.0f, -159.28f }, .yaw = 0.0f, .landing = { -915.0f, 1615.0f, -159.23f } };
    constexpr HatchPlace kInside{ .pos = { -0.77f, -4.79f, 8.48f }, .yaw = kHalfPi, .landing = { -0.77f, -5.80f, 8.48f } };

    HatchShaft MakeShaft()
    {
        const auto shaft = BuildHatchShaft(kOutside, kInside, kShipZ);
        CHECK(shaft.has_value());
        return shaft.value_or(HatchShaft{});
    }

    // To the right of the middle of a hatch, towards its ladder, and above its floor.
    Vec3 At(const HatchShaft& shaft, bool isInside, float right, float ahead, float up)
    {
        const auto& hatch = shaft.End(isInside);
        return PlaceFrom(hatch.pos, hatch.yaw, { right, ahead, up });
    }
}

void TestHatchShaft()
{
    const auto shaft = MakeShaft();
    CHECK(Near(shaft.height, 3.55f));
    CHECK(Near(shaft.outside.ahead.y, 1.0f) && Near(shaft.outside.right.x, 1.0f));
    CHECK(Near(shaft.inside.ahead.x, 1.0f) && Near(shaft.inside.right.y, -1.0f));

    // An interior whose heights are the world's own works too. Hatches of two ships, or two on one floor, do not.
    auto lifted = kInside;
    lifted.pos.z = kOutside.pos.z + 3.5f;
    const auto sameHeights = BuildHatchShaft(kOutside, lifted, 200.0f);
    CHECK(sameHeights && Near(sameHeights->height, 3.5f));
    CHECK(!BuildHatchShaft(kOutside, kInside, 0.0f));
    CHECK(!BuildHatchShaft(kOutside, kInside, kShipZ - 3.0f));
    CHECK(!BuildHatchShaft(HatchPlace{ .pos = { NAN, 0.0f, 0.0f } }, kInside, kShipZ));
    CHECK(!BuildHatchShaft(kOutside, kInside, NAN));

    // The game's own spots beside the hatches are kept. One over the hole or far away gives way to one behind the hatch.
    CHECK(IsNear(shaft.outside.landing, kOutside.landing));
    CHECK(IsNear(shaft.inside.landing, kInside.landing));
    for (const Vec3 unusable : { Vec3{}, Vec3{ -0.77f, -4.60f, 8.48f }, Vec3{ -0.77f, -5.80f, 6.0f }, Vec3{ NAN, 0.0f, 0.0f } }) {
        auto inside = kInside;
        inside.landing = unusable;
        const auto fixed = BuildHatchShaft(kOutside, inside, kShipZ);
        CHECK(fixed && IsNear(fixed->inside.landing, { -0.77f - 1.20f, -4.79f, 8.48f }));
    }
    auto noSpot = kOutside;
    noSpot.landing = {};
    const auto fixedOutside = BuildHatchShaft(noSpot, kInside, kShipZ);
    CHECK(fixedOutside && IsNear(fixedOutside->outside.landing, { -917.0f, 1615.0f - 1.20f, -159.28f + 0.10f }));

    // The way across keeps the place in the shaft and turns with the hatches, there and back
    const Vec3 below = At(shaft, false, 0.30f, -0.20f, 2.0f);
    const Vec3 above = CarryAcrossShaft(shaft, below, true);
    CHECK(IsNear(above, { -0.77f - 0.20f, -4.79f - 0.30f, 8.48f - 1.55f }));
    CHECK(IsNear(CarryAcrossShaft(shaft, above, false), below));
    CHECK(Near(MetersAboveFoot(shaft, below, false), 2.0f) && Near(MetersAboveFoot(shaft, above, true), 2.0f));
    CHECK(Near(MetersFromHatch(shaft, below, false), std::hypot(0.30f, 0.20f)));

    // Someone who faces the ladder faces it on the other side too. The camera's way goes by the same frame.
    const auto up = BuildHatchFrame(shaft, true);
    CHECK(up.valid && Near(up.deltaYawRad, kHalfPi));
    CHECK(Near(BuildHatchFrame(shaft, false).deltaYawRad, -kHalfPi));
    const auto camera = TransformPointAcrossDoorway(up, At(shaft, false, 0.5f, -2.0f, 3.1f));
    CHECK(camera.valid && IsNear(camera.posB, At(shaft, true, 0.5f, -2.0f, 3.1f - shaft.height)));
}

void TestOpenHatch()
{
    const auto shaft = MakeShaft();

    // It never shuts on the player. Inside it does soon after, and outside it stays open near the ship if that is wanted.
    for (const bool isInside : { false, true }) {
        for (const bool keepOpen : { false, true }) {
            CHECK(!ShouldShutHatch(shaft, At(shaft, isInside, 1.05f, 0.0f, 0.0f), isInside, 999.0f, keepOpen));
            CHECK(!ShouldShutHatch(shaft, At(shaft, isInside, 0.0f, 0.0f, -3.0f), isInside, 999.0f, keepOpen));
            CHECK(!ShouldShutHatch(shaft, Vec3{ NAN, 0.0f, 0.0f }, isInside, 999.0f, keepOpen));
            CHECK(!ShouldShutHatch(shaft, At(shaft, isInside, 1.5f, 0.0f, 0.0f), isInside, 5.0f, keepOpen));
        }
        CHECK(ShouldShutHatch(shaft, At(shaft, isInside, 1.5f, 0.0f, 0.0f), isInside, 10.5f, false));
        CHECK(!ShouldShutHatch(shaft, At(shaft, isInside, 1.5f, 0.0f, 0.0f), isInside, 999.0f, true));
    }
    CHECK(ShouldShutHatch(shaft, At(shaft, true, 2.1f, 0.0f, 0.0f), true, 0.1f, true));
    CHECK(ShouldShutHatch(shaft, At(shaft, false, 5.0f, 0.0f, 0.0f), false, 1.0f, false));
    CHECK(!ShouldShutHatch(shaft, At(shaft, false, 15.0f, 0.0f, 0.0f), false, 60.0f, true));
    CHECK(ShouldShutHatch(shaft, At(shaft, false, 31.0f, 0.0f, 0.0f), false, 2.0f, true));

    // Who is in its way, and who would be left in the air by it. That is asked for a save, too.
    for (const bool isInside : { false, true }) {
        CHECK(IsInHatchsWay(shaft, At(shaft, isInside, 1.05f, 0.0f, 0.0f), isInside));
        CHECK(IsInHatchsWay(shaft, Vec3{ NAN, 0.0f, 0.0f }, isInside));
        CHECK(!IsInHatchsWay(shaft, At(shaft, isInside, 1.5f, 0.0f, 0.0f), isInside));
        CHECK(!IsInShaft(shaft, At(shaft, isInside, 0.0f, 0.0f, 0.0f), isInside));  // on the floor of that side
        CHECK(!IsInShaft(shaft, At(shaft, isInside, 1.5f, 0.0f, isInside ? -1.0f : 1.0f), isInside));
        CHECK(IsInShaft(shaft, At(shaft, isInside, 0.3f, 0.3f, isInside ? -1.0f : 1.0f), isInside));
    }

    // On the Hope 4 the floor is solid again before a climber reaches the foot, and stays so while they get off
    {
        bool isOpen = false;
        for (float up = 0.0f; up <= 4.0f; up += 0.012f) {
            isOpen = IsUpInShaft(up, isOpen);
            CHECK(isOpen == (up >= 0.5f));  // a player is 1.8 m tall, and the roof starts at 2.9 m
        }
        for (float up = 4.0f; up >= -1.3f; up -= 0.012f) {
            isOpen = IsUpInShaft(up, isOpen);
            CHECK(isOpen == (up >= 0.35f));
        }
    }

    // The roof lets nobody through but those who jump, boost or fall through the hatch
    const auto passes = [&](bool isInside, float aside, float aboveFoot, float speedUp, bool wasPassing) {
        return IsPassingBayRoof(shaft, At(shaft, isInside, 0.0f, -aside, aboveFoot - (isInside ? shaft.height : 0.0f)), isInside, speedUp, wasPassing);
    };
    CHECK(!passes(false, 0.0f, 0.05f, 0.0f, false));  // on the floor right below it
    CHECK(!passes(false, 1.4f, 1.40f, 1.0f, false));  // up on the wall of the bay
    CHECK(passes(false, 0.2f, 0.68f, 3.0f, false));
    CHECK(passes(false, 0.98f, 0.68f, 0.0f, true) && !passes(false, 0.98f, 0.68f, 0.0f, false));
    CHECK(!passes(false, 1.10f, 0.68f, 0.0f, true));
    CHECK(!passes(false, 0.0f, 0.60f, -3.0f, true));  // the floor is back before they land
    CHECK(passes(true, 0.0f, 2.78f, -2.0f, false));
    CHECK(!passes(true, 1.41f, shaft.height, 0.0f, false));

    // Past the middle of the shaft they come out on the other side, at the same place and height
    const float middle = shaft.height / 2.0f;
    const Vec3  boosting = At(shaft, false, 0.30f, -0.20f, 2.35f);
    const auto  arrival = FindFreeCrossing(shaft, boosting, false);
    CHECK(arrival && IsNear(*arrival, At(shaft, true, 0.30f, -0.20f, 2.35f - shaft.height)));
    CHECK(!FindFreeCrossing(shaft, At(shaft, false, 0.0f, 0.0f, 1.95f), false));  // a jump without a boost
    CHECK(arrival && !FindFreeCrossing(shaft, *arrival, true));  // and not straight back
    const Vec3 falling = At(shaft, true, 0.0f, 0.0f, -middle - 0.20f);
    const auto landing = FindFreeCrossing(shaft, falling, true);
    CHECK(landing && IsNear(*landing, At(shaft, false, 0.0f, 0.0f, middle - 0.20f)));
    CHECK(!FindFreeCrossing(shaft, At(shaft, true, 0.0f, 1.71f, -middle - 0.20f), true));
    CHECK(!FindFreeCrossing(shaft, At(shaft, true, 0.0f, 0.0f, -10.0f), true));
    CHECK(!FindFreeCrossing(shaft, Vec3{ NAN, 0.0f, 0.0f }, true));

    // The ladder turns solid again once the player stands clear of it
    for (const bool isInside : { false, true }) {
        const auto isClear = [&](float right, float ahead) { return IsClearOfLadder(shaft, At(shaft, isInside, right, ahead, 0.0f), isInside); };
        CHECK(IsClearOfLadder(shaft, shaft.End(isInside).landing, isInside));
        CHECK(isClear(0.0f, 0.18f));  // dropped off partway
        CHECK(!isClear(0.0f, kHatchToLadderMeters));
        CHECK(!isClear(0.0f, 0.40f));
        CHECK(!isClear(0.7f, kHatchToLadderMeters));
        CHECK(!isClear(0.0f, 1.3f));
        CHECK(isClear(1.0f, kHatchToLadderMeters));
        CHECK(isClear(0.0f, 1.6f));
    }

    // Nobody is pulled through a ladder that stands free, whichever way the hatch is turned
    for (const float yaw : { 0.0f, 1.5708f, 4.0f }) {
        const Vec3 hatch{ 12.0f, -30.0f, 4.0f };
        const auto isInFront = [&](float right, float ahead) { return IsInFrontOfLadder(hatch, yaw, PlaceFrom(hatch, yaw, { right, ahead, 0.0f })); };
        CHECK(isInFront(0.0f, 0.0f));
        CHECK(isInFront(0.0f, -1.2f));  // where the game puts whoever arrives
        CHECK(isInFront(1.5f, 0.2f));
        CHECK(!isInFront(0.0f, 0.6f));
        CHECK(!isInFront(0.0f, 1.6f));
        CHECK(!isInFront(-1.5f, 1.0f));
        CHECK(IsClearOfLadder(hatch, yaw, hatch));
        CHECK(!IsClearOfLadder(hatch, yaw, PlaceFrom(hatch, yaw, { 0.0f, 0.4f, 0.0f })));
    }

    // Turning the hatch's collision leaves the ladder where it is and takes the lid off the opening
    {
        // A hatch turned 90 degrees somewhere in the bay: its x axis is -Y, its y axis +X
        const BodyTransform closed{ 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, -930.0f, 1621.0f, -159.0f, 1.0f };
        const auto          place = [](const BodyTransform& body, Vec3 local) {
            return Vec3{
                body[0] * local.x + body[4] * local.y + body[8] * local.z + body[12],
                body[1] * local.x + body[5] * local.y + body[9] * local.z + body[13],
                body[2] * local.x + body[6] * local.y + body[10] * local.z + body[14]
            };
        };
        const auto open = TurnHalfAroundLadder(closed);
        const Vec3 ladderFoot{ 0.0f, kHatchToLadderMeters, 0.0f };
        CHECK(IsNear(place(open, ladderFoot), place(closed, ladderFoot)));
        CHECK(IsNear(place(open, { 0.4f, kHatchToLadderMeters + 0.1f, 2.0f }), place(closed, { -0.4f, kHatchToLadderMeters - 0.1f, 2.0f })));
        // The lid reaches from 0.91 m in front of the hatch's middle to 0.89 m behind it. Its nearest edge is now the back one.
        CHECK(IsNear(place(open, { 0.0f, 0.894f, 0.0f }), { -930.0f + 0.686f, 1621.0f, -159.0f }));
        CHECK(IsNear(place(open, { 0.0f, -0.909f, 0.0f }), { -930.0f + 2.489f, 1621.0f, -159.0f }));
        const auto closedAgain = TurnHalfAroundLadder(open);
        for (std::size_t i = 0; i < closed.size(); ++i) {
            CHECK(Near(closedAgain[i], closed[i]));
        }
    }

    // The open hatch's prompt shows while standing at the ladder with the view on it
    {
        const auto looksAt = [&](bool isInside, Vec3 feet, Vec3 target) {
            const Vec3 eye{ feet.x, feet.y, feet.z + kEyeMeters };
            return IsLookingAtLadder(shaft, feet, isInside, eye, { target.x - eye.x, target.y - eye.y, target.z - eye.z });
        };

        // In the bay, from the side: level at the ladder, at its rungs, and up at the opening
        const auto low = [&](float right, float ahead, float up) { return At(shaft, false, right, 0.18f + ahead, up); };
        const Vec3 below = low(1.15f, 0.0f, 0.05f);
        CHECK(looksAt(false, below, low(0.0f, 0.0f, 1.70f)));
        CHECK(looksAt(false, below, low(0.0f, 0.52f, 1.05f)));
        CHECK(looksAt(false, below, low(0.0f, 0.0f, shaft.height)));
        // Not past it, the other way, at the floor in front of it, or from across the bay
        CHECK(!looksAt(false, below, low(0.0f, 2.0f, 1.70f)));
        CHECK(!looksAt(false, below, low(4.0f, 0.0f, 1.70f)));
        CHECK(!looksAt(false, below, low(1.05f, 0.0f, 0.05f)));
        CHECK(!looksAt(false, low(3.0f, 0.0f, 0.05f), low(0.0f, 0.0f, 1.70f)));
        // Right below the hatch, where a drop through it ends, any way they look but down
        CHECK(looksAt(false, At(shaft, false, 0.01f, 0.0f, 0.05f), At(shaft, false, 0.01f, 1.0f, 1.70f)));
        CHECK(looksAt(false, At(shaft, false, 0.01f, 0.0f, 0.05f), At(shaft, false, 0.01f, 0.0f, shaft.height)));
        // The third-person camera is behind and beside the player
        CHECK(IsLookingAtLadder(shaft, below, false, low(4.0f, 0.4f, 1.95f), { -4.0f, -0.2f, -0.6f }));
        CHECK(!IsLookingAtLadder(shaft, below, false, low(4.0f, 0.4f, 1.95f), { -4.0f, 2.0f, -0.6f }));

        // Inside: down at the opening and at the top of the ladder, but not level across the room
        const auto high = [&](float right, float ahead, float up) { return At(shaft, true, right, 0.18f + ahead, up); };
        const Vec3 beside = high(1.01f, 0.0f, 0.05f);
        CHECK(looksAt(true, beside, high(0.0f, 0.0f, 0.0f)));
        CHECK(looksAt(true, beside, high(0.0f, 0.0f, 1.0f)));
        CHECK(!looksAt(true, beside, high(0.0f, 0.0f, 1.70f)));
        CHECK(!looksAt(true, beside, high(3.0f, 0.0f, 0.0f)));
        // Straight down only counts over the opening
        CHECK(looksAt(true, high(0.6f, 0.0f, 0.05f), high(0.6f, 0.0f, -1.7f)));
        CHECK(!looksAt(true, beside, high(1.01f, 0.0f, -1.7f)));
        // Falling or boosting through the hatch stays free
        CHECK(!looksAt(true, high(0.0f, 0.0f, -1.0f), high(0.0f, 0.0f, -1.7f)));
        CHECK(!looksAt(true, high(0.0f, 0.0f, 1.5f), high(0.0f, 0.0f, 0.0f)));
        // Bad input never shows it
        CHECK(!looksAt(false, below, Vec3{ NAN, 0.0f, 0.0f }));
        CHECK(!IsLookingAtLadder(shaft, below, false, below, Vec3{}));
    }

    // The prompt hangs from the middle of the lid. When that is not in front of the camera, a spot on the ladder is
    {
        const Vec3 lid = At(shaft, false, 0.025f, -0.006f, 2.948f);  // from the model
        const auto spot = FindLadderPromptSpot(shaft, lid);
        CHECK(spot && IsNear(*spot, At(shaft, false, 0.0f, kHatchToLadderMeters, 1.5f)));
        // Seen from right below the hatch, facing the ladder. The first-person camera is a little ahead of the feet.
        const auto isInFront = [&](const Vec3& target, float pitchDownDeg) {
            const Vec3  eye = At(shaft, false, 0.0f, 0.1f, kEyeMeters);
            const float pitch = pitchDownDeg * std::numbers::pi_v<float> / 180.0f;
            return (target.y - eye.y) * std::cos(pitch) - (target.z - eye.z) * std::sin(pitch) > 0.0f;
        };
        CHECK(!isInFront(lid, 0.0f) && isInFront(lid, -10.0f));
        CHECK(spot && isInFront(*spot, 0.0f) && isInFront(*spot, 60.0f));
        // Somebody else's prompt
        CHECK(!FindLadderPromptSpot(shaft, At(shaft, false, 0.0f, 0.0f, 1.0f)));
        CHECK(!FindLadderPromptSpot(shaft, At(shaft, false, 0.5f, 0.0f, 2.948f)));
        CHECK(!FindLadderPromptSpot(shaft, Vec3{ NAN, lid.y, lid.z }));
    }

    // Others arrive beside the hole, or not at all
    CHECK(IsBesideHatch(0.75f) && !IsBesideHatch(0.74f) && !IsBesideHatch(NAN));
}
