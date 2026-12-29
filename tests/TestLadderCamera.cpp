#include "LadderCamera.h"
#include "TestHarness.h"

#include <cmath>
#include <numbers>

using namespace OSF::Seamless;
using namespace OSF::Seamless::Tests;

namespace
{
    constexpr float kNeckMeters = 1.525f;
    constexpr float kStepMeters = 0.01f;

    void CheckWholeClimb(const LadderShape& ladder)
    {
        const float ladderHeight = ladder.height;
        const auto  atFoot = ComputeCameraPlace(0.0f, ladder);
        CHECK(atFoot.amount == 0.0f);

        auto before = atFoot;
        for (float climbed = kStepMeters; climbed <= ladderHeight; climbed += kStepMeters) {
            const auto  place = ComputeCameraPlace(climbed, ladder);
            const float neck = climbed + kNeckMeters;
            const float aboveFloor = neck - ladderHeight;
            if (neck >= ladder.undersideMeters && aboveFloor <= 0.0f) {
                CHECK(place.amount == 1.0f && Near(place.meters, 0.58f));
            }
            // Wherever somebody looks, a camera that is still below the floor of the ship is inside the opening.
            if (aboveFloor > 0.0f) {
                CHECK(place.meters <= std::hypot(aboveFloor, 0.65f));
            }
            CHECK(Near(place.meters * std::sin(place.angle), 0.29f));  // as far to the right all the way
            CHECK(place.amount >= before.amount && place.amount - before.amount < 0.02f);
            CHECK(std::fabs(place.meters - before.meters) < 0.01f && std::fabs(place.angle - before.angle) < 0.01f);
            before = place;
        }

        const auto atTop = ComputeCameraPlace(ladderHeight, ladder);
        CHECK(atTop.amount == 1.0f && Near(atTop.meters, 0.95f));
    }

    constexpr float kPi = std::numbers::pi_v<float>;

    // The axes of a camera that is held upright.
    CameraAxes Looking(float yaw, float pitch)
    {
        return TurnCameraAxes({ .right = { 1.0f, 0.0f, 0.0f }, .ahead = { 0.0f, 1.0f, 0.0f }, .up = { 0.0f, 0.0f, 1.0f } }, yaw, pitch);
    }

    bool IsSamePlace(const Vec3& a, const Vec3& b)
    {
        return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z);
    }

    constexpr ViewFrame kEyes{ .view = PlayerView::kFirstPerson };
    constexpr ViewFrame kEyesClimbing{ .view = PlayerView::kFirstPerson, .isClimbing = true };
    constexpr ViewFrame kBehind{ .view = PlayerView::kThirdPerson };
    constexpr ViewFrame kBehindClimbing{ .view = PlayerView::kThirdPerson, .isClimbing = true };

    // Goes through a glide in frames of 20 ms. The game wants the camera in the same place all the time.
    void CheckGlide(const CameraPose& from, const CameraPose& to)
    {
        constexpr double kStartMs = 5000.0;
        constexpr double kFrameMs = 20.0;
        CameraGlide      glide;
        CHECK(!glide.IsUnderWay(kStartMs));
        glide.Follow(kBehind, kBehindClimbing, from, 0.0, kStartMs);
        CHECK(IsSamePlace(glide.ComputePose(to, kStartMs).pos, from.pos));
        CHECK(Near(glide.ComputePose(to, kStartMs).yaw, from.yaw) && Near(glide.ComputePose(to, kStartMs).pitch, from.pitch));

        const float nearest = std::fmin(std::hypot(from.pos.x, from.pos.y), std::hypot(to.pos.x, to.pos.y));
        auto        before = from;
        double      ms = kStartMs;
        for (; glide.IsUnderWay(ms); ms += kFrameMs) {
            const auto pose = glide.ComputePose(to, ms);
            CHECK(std::hypot(pose.pos.x - before.pos.x, pose.pos.y - before.pos.y, pose.pos.z - before.pos.z) < 0.2f);
            CHECK(std::fabs(WrapAnglePi(pose.yaw - before.yaw)) < 0.2f);
            CHECK(std::hypot(pose.pos.x, pose.pos.y) >= nearest - 1e-3f);  // never through the player
            before = pose;
        }
        CHECK(ms - kStartMs > 400.0 && ms - kStartMs < 700.0);
        CHECK(std::hypot(to.pos.x - before.pos.x, to.pos.y - before.pos.y, to.pos.z - before.pos.z) < 0.05f);
        CHECK(IsSamePlace(glide.ComputePose(to, ms).pos, to.pos) && Near(WrapAnglePi(glide.ComputePose(to, ms).yaw - to.yaw), 0.0f));
    }

    void TestGlideStarts()
    {
        constexpr double     kNowMs = 5000.0;
        constexpr CameraPose kShown{ .pos = { 0.2f, -0.9f, 1.95f } };
        const auto           startsGlide = [&](const ViewFrame& last, const ViewFrame& now, double sinceLadderMs = 0.0) {
            CameraGlide glide;
            glide.Follow(last, now, kShown, sinceLadderMs, kNowMs);
            return glide.IsUnderWay(kNowMs);
        };
        CHECK(startsGlide(kEyes, kBehind));
        CHECK(startsGlide(kEyes, kBehindClimbing));
        CHECK(startsGlide(kBehind, kBehindClimbing));
        CHECK(startsGlide(kBehindClimbing, kBehind));
        CHECK(startsGlide(kBehindClimbing, kBehind, 900.0));  // the change of cells came in between
        CHECK(!startsGlide(kBehindClimbing, kBehindClimbing));
        CHECK(!startsGlide(kEyes, kBehind, 1100.0));  // the player's own change of the view, away from a ladder
        CHECK(!startsGlide({}, kBehind));

        // The arms of first person are there at once, so the camera has to be in front of them at once.
        CHECK(!startsGlide(kBehindClimbing, kEyes));
        CHECK(!startsGlide(kBehindClimbing, kEyesClimbing));
        CHECK(!startsGlide(kBehind, kEyes));
        CHECK(!startsGlide(kEyesClimbing, kEyes));

        // That is also so when a climb is given up while the camera is still on its way, whenever the ladder last had it.
        CameraGlide glide;
        glide.Follow(kEyes, kBehind, kShown, 0.0, kNowMs);
        glide.Follow(kBehind, kBehind, kShown, 100.0, kNowMs + 100.0);
        CHECK(glide.IsUnderWay(kNowMs + 100.0));
        glide.Follow(kBehind, kEyes, kShown, 1100.0, kNowMs + 200.0);
        CHECK(!glide.IsUnderWay(kNowMs + 200.0));
    }

    void TestGlide()
    {
        // East is to the right of north, and up is up.
        const auto axes = Looking(kPi / 2.0f, 0.0f);
        CHECK(IsSamePlace(axes.ahead, { 1.0f, 0.0f, 0.0f }) && IsSamePlace(axes.right, { 0.0f, -1.0f, 0.0f }));
        const auto raised = Looking(0.0f, kPi / 6.0f);
        CHECK(IsSamePlace(raised.ahead, { 0.0f, 0.866f, 0.5f }) && IsSamePlace(raised.up, { 0.0f, -0.5f, 0.866f }) && raised.right.x == 1.0f);

        // Somebody who faces east, with the camera behind and to their right. It looks 0.3 to the left of that, and down.
        const Vec3 player{ 100.0f, 50.0f, -3.0f };
        const Vec3 camera{ 98.5f, 49.5f, -1.2f };
        const auto pose = ComputeCameraPose(camera, Looking(kPi / 2.0f - 0.3f, -0.2f), player, kPi / 2.0f);
        CHECK(IsSamePlace(pose.pos, { 0.5f, -1.5f, 1.8f }));
        CHECK(Near(pose.yaw, -0.3f) && Near(pose.pitch, -0.2f));
        CHECK(IsSamePlace(ComputeCameraPos(pose, player, kPi / 2.0f), camera));

        // The user's climbs: out of the eyes at the foot, and from a view to the side.
        const CameraPose eyes{ .pos = { 0.0f, -0.02f, 1.67f }, .pitch = 0.9f };
        CheckGlide(eyes, { .pos = { 0.48f, -1.41f, 1.05f }, .pitch = 0.9f });
        CheckGlide({ .pos = { -0.93f, -0.15f, 1.9f }, .yaw = 1.94f }, { .pos = { 0.19f, -0.95f, 2.05f } });
        CheckGlide({ .pos = { -0.3f, 0.9f, 1.9f }, .yaw = 3.0f }, { .pos = { -0.2f, -0.9f, 1.9f }, .yaw = -0.1f });
    }
}

void TestLadderCamera()
{
    CheckWholeClimb(BuildBayLadder(3.50f));
    CheckWholeClimb(BuildBayLadder(4.05f));

    // Measured on the ladder with the zoom all the way in: 1.966 m left of the way, and 0.429 m that always stay.
    constexpr Vec3 kClimber{ -923.560f, 1617.780f, -156.730f };
    constexpr Vec3 kCamera{ -923.987f, 1620.035f, -154.519f };
    constexpr float kHalfway = 0.429f + 1.966f / 2.0f;
    CHECK(Near(ComputeCameraShare(kClimber, kCamera, { .amount = 1.0f, .meters = kHalfway }), 0.5f));
    CHECK(Near(ComputeCameraShare(kClimber, kCamera, { .amount = 0.5f, .meters = kHalfway }), 0.75f));
    CHECK(Near(ComputeCameraShare(kClimber, kCamera, { .amount = 0.0f, .meters = kHalfway }), 1.0f));
    CHECK(Near(ComputeCameraShare(kClimber, kCamera, { .amount = 1.0f, .meters = 0.2f }), 0.0f));
    CHECK(Near(ComputeCameraShare(kClimber, kCamera, { .amount = 1.0f, .meters = 3.0f }), 1.0f));

    // This climber faces south, so west is to their right.
    constexpr float kSixth = std::numbers::pi_v<float> / 6.0f;
    const auto      turned = TurnCamera(kClimber, Vec3{ kClimber.x, kClimber.y + 0.5f, -155.0f }, kSixth);
    CHECK(Near(turned.x, kClimber.x - 0.25f) && Near(turned.y, kClimber.y + 0.433f) && turned.z == -155.0f);

    // In the first climbs with it the game had the camera 19 degrees to the right by itself, 1.47 m away.
    constexpr float       kSouth = std::numbers::pi_v<float>;
    constexpr CameraPlace kThere{ .amount = 1.0f, .meters = 0.58f, .angle = kSixth };
    const auto            standsAt = [&](float right, float behind) { return Vec3{ kClimber.x - right, kClimber.y + behind, -155.0f }; };
    const float           missing = ComputeCameraTurn(kClimber, kSouth, standsAt(0.49f, 1.39f), kThere);
    CHECK(Near(missing, kSixth - std::atan2(0.49f, 1.39f)));
    const auto there = TurnCamera(kClimber, standsAt(0.49f, 1.39f), missing);
    CHECK(Near(kClimber.x - there.x, std::hypot(0.49f, 1.39f) * std::sin(kSixth)));
    CHECK(Near(ComputeCameraTurn(kClimber, kSouth, standsAt(0.49f, 1.39f), { .amount = 0.5f, .meters = 0.58f, .angle = kSixth }), missing / 2.0f));
    CHECK(ComputeCameraTurn(kClimber, kSouth, standsAt(0.49f, 1.39f), { .amount = 0.0f, .meters = 0.58f, .angle = kSixth }) == 0.0f);
    CHECK(Near(ComputeCameraTurn(kClimber, kSouth, standsAt(0.0f, 1.0f), kThere), kSixth));
    // Farther to the right already, and on the other side.
    CHECK(ComputeCameraTurn(kClimber, kSouth, standsAt(1.0f, 1.0f), kThere) == 0.0f);
    CHECK(Near(ComputeCameraTurn(kClimber, kSouth, standsAt(-1.0f, 0.2f), kThere), kSixth));
    // The same for a climber who faces west.
    CHECK(Near(ComputeCameraTurn(Vec3{}, 1.5f * kSouth, Vec3{ 1.39f, 0.49f, 0.0f }, kThere), missing));

    TestGlideStarts();
    TestGlide();

    // Straight above there is no side.
    const auto above = TurnCamera(kClimber, Vec3{ kClimber.x, kClimber.y, -154.0f }, kSixth);
    CHECK(Near(above.x, kClimber.x) && Near(above.y, kClimber.y));
}
