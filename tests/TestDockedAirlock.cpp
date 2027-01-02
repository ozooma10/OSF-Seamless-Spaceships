#include "DockedAirlockPolicy.h"
#include "TestHarness.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

using namespace OSF::Seamless;

namespace
{
    constexpr float kQuarterTurn = AirlockPlugin::kQuarterTurn;

    [[nodiscard]] bool Near(const Vec3& a, const Vec3& b)
    {
        return Tests::Near(a.x, b.x) && Tests::Near(a.y, b.y) && Tests::Near(a.z, b.z);
    }

    [[nodiscard]] RayHit Floor(float z)
    {
        return { .point = { 0.0f, 0.0f, z }, .normal = { 0.0f, 0.0f, 1.0f }, .layer = 1u };
    }

    [[nodiscard]] std::vector<RayResult> Floors(std::size_t count, float z)
    {
        return { count, Floor(z) };
    }
}

void TestAirlockParts()
{
    using namespace AirlockPlugin;

    for (const auto side : { AirlockSide::kShip, AirlockSide::kStation }) {
        const auto  parts = PartsOf(side);
        const float along = side == AirlockSide::kShip ? 1.0f : -1.0f;
        CHECK(parts.back().localFormId == kOuterDoors[std::to_underlying(side)]);
        CHECK(std::ranges::count(parts, kOuterDoors[std::to_underlying(side)], &AirlockPart::localFormId) == 1);
        // Everything stands between the outer door and the far end, which is towards the docking door on both sides.
        CHECK(std::ranges::all_of(parts, [&](const AirlockPart& part) {
            return part.pos.y * along >= 0.0f && part.pos.y * along <= kAirlockLengthMeters;
        }));
        CHECK(std::ranges::any_of(parts, [&](const AirlockPart& part) { return Tests::Near(part.pos.y * along, kAirlockLengthMeters); }));
    }
    CHECK(OtherSide(AirlockSide::kShip) == AirlockSide::kStation);
    CHECK(OtherSide(AirlockSide::kStation) == AirlockSide::kShip);

    CHECK(FindDockingDoor(0x00169FABu) != nullptr);
    CHECK(FindDockingDoor(0x0005E82Fu) != nullptr);
    CHECK(FindDockingDoor(0x00009CF4u) == nullptr);  // ShipDockingHatchCeiling01
    CHECK(FindDockingDoor(0x00205AA6u) == nullptr);  // ShipDockingHatchFloor
    CHECK(IsLadderOrHatch(0x002CC223u) && !IsLadderOrHatch(0x00169FABu));
}

void TestAirlockPlacement()
{
    // A door of a ship that is turned some way, with the deck a little above it as in a HopeTech spine.
    for (const float yaw : { 0.0f, 0.7f, kQuarterTurn, -2.9f }) {
        const DockingDoorPlace door{ .pos = { 12.0f, -7.0f, 3.0f }, .yaw = yaw, .metersToOuterDoor = 4.6f };
        constexpr float        kDeck = 3.084f;

        const Vec3 point = door.At(2.0f, 0.5f, 1.0f);
        CHECK(Near(door.Measure(point), { 2.0f, 0.5f, 1.0f }));
        CHECK(Tests::Near(point.z, 4.0f));

        for (const auto side : { AirlockSide::kShip, AirlockSide::kStation }) {
            const auto  frame = PlaceAirlock(side, door, kDeck);
            const float along = side == AirlockSide::kShip ? 1.0f : -1.0f;
            CHECK(Near(door.Measure(frame.outerDoor), { 4.6f, 0.0f, 0.084f }));
            // The far end is next to the docking door, and ends before its leaf.
            const Vec3 farEnd = frame.ToWorld({ 0.0f, along * kAirlockLengthMeters, 0.0f });
            CHECK(Near(door.Measure(farEnd), { 0.6f, 0.0f, 0.084f }));
            CHECK(Near(frame.ToLocal(farEnd), { 0.0f, along * kAirlockLengthMeters, 0.0f }));
            CHECK(std::fabs(frame.yaw) <= std::numbers::pi_v<float> + 1e-5f);

            CHECK(frame.Holds(door.At(2.6f, 0.0f, 0.1f)));
            CHECK(frame.Holds(door.At(5.0f, 0.0f, 0.1f)));  // in the way of the door
            CHECK(!frame.Holds(door.At(6.0f, 0.0f, 0.1f)));
            CHECK(frame.Holds(door.At(6.0f, 0.0f, 0.1f), 1.0f));
            CHECK(!frame.Holds(door.At(2.6f, 1.6f, 0.1f)));
            CHECK(!frame.Holds(door.At(2.6f, 0.0f, 3.5f)));
        }
    }
    // Both rooms lie the same way as the chamber: one walks along +y from the ship to the station.
    const DockingDoorPlace door{ .metersToOuterDoor = 4.6f };
    CHECK(Near(PlaceAirlock(AirlockSide::kShip, door, 0.0f).ToWorld({ 0.0f, 1.0f, 0.0f }), { -3.6f, 0.0f, 0.0f }));
    CHECK(Near(PlaceAirlock(AirlockSide::kStation, door, 0.0f).ToWorld({ 0.0f, -1.0f, 0.0f }), { -3.6f, 0.0f, 0.0f }));
}

void TestBerthDeck()
{
    const DockingDoorPlace door{ .pos = { 1.0f, 2.0f, 10.0f }, .yaw = 0.4f, .metersToOuterDoor = 4.6f };
    const auto             rays = AimAtDeck(door);
    CHECK(rays.size() == 25u);
    for (const auto& ray : rays) {
        const Vec3 from = door.Measure(ray.from);
        const Vec3 to = door.Measure(ray.to);
        CHECK(std::fabs(from.x - 4.6f) < 0.31f && std::fabs(from.y) < 0.61f);
        CHECK(Tests::Near(from.x, to.x) && Tests::Near(from.y, to.y) && from.z > 0.9f && to.z < -0.3f);
    }

    CHECK(ReadDeck(Floors(25, 10.084f), 10.0f) == 10.084f);
    // Plates with gaps between them. The door goes on the plates.
    auto plates = Floors(25, 10.0f);
    for (const std::size_t i : { 3, 7, 9, 11 }) {
        plates[i] = Floor(10.00485f);
    }
    CHECK(ReadDeck(plates, 10.0f) == 10.00485f);

    using enum BerthProblem;
    const auto problemOf = [](std::span<const RayResult> hits) { return ReadDeck(hits, 10.0f).error_or(kPassageway); };
    CHECK(problemOf({}) == kNoFloor);
    auto some = Floors(25, 10.0f);
    some[4].reset();
    CHECK(problemOf(some) == kNoFloor);
    some[4] = Floor(10.02f);  // a single bump
    CHECK(problemOf(some) == kUnevenFloor);
    some[4] = Floor(9.95f);
    CHECK(problemOf(some) == kUnevenFloor);
    some[4] = RayHit{ .point = { 0.0f, 0.0f, 10.0f }, .normal = { 0.3f, 0.0f, 0.95f }, .layer = 1u };
    CHECK(problemOf(some) == kUnevenFloor);
    some[4] = RayHit{ .point = { 0.0f, 0.0f, 10.0f }, .normal = { 0.0f, 0.0f, 1.0f }, .layer = 30u };
    CHECK(problemOf(some) == kUnevenFloor);
    CHECK(problemOf(Floors(25, 10.3f)) == kFloorTooFar);
    CHECK(problemOf(Floors(25, std::nanf(""))) == kUnevenFloor);
}

void TestBerthClearance()
{
    const DockingDoorPlace door{ .pos = { 1.0f, 2.0f, 10.0f }, .yaw = -1.1f, .metersToOuterDoor = 4.75f };
    constexpr float        kDeck = 10.084f;

    const auto floorRays = AimAtFloor(door, kDeck);
    CHECK(floorRays.size() > 200u && floorRays.size() < 300u);
    for (const auto& ray : floorRays) {
        const Vec3 from = door.Measure(ray.from);
        CHECK(from.x > 0.75f && from.x < 5.56f && std::fabs(from.y) < 0.61f);
        CHECK(Tests::Near(ray.from.z, kDeck + 1.8f) && Tests::Near(ray.to.z, kDeck - 0.05f));
    }

    const auto wallRays = AimAlongRoom(door, kDeck);
    CHECK(wallRays.size() == 144u);
    const auto [lowest, highest] = std::ranges::minmax(wallRays, {}, [](const Ray& ray) { return ray.from.z; });
    CHECK(Tests::Near(lowest.from.z, kDeck + 0.4f) && Tests::Near(highest.from.z, kDeck + 1.8f));
    CHECK(Near(wallRays[0].from, wallRays[1].to) && Near(wallRays[0].to, wallRays[1].from));

    const std::size_t count = floorRays.size();
    CHECK(!ReadFloor(Floors(count, kDeck), kDeck));
    auto hits = Floors(count, kDeck);
    hits[20] = Floor(kDeck + 0.02f);  // the rim of a HopeTech floor
    CHECK(!ReadFloor(hits, kDeck));
    hits[20] = Floor(kDeck + 0.048f);  // a cable cover in The Den
    CHECK(ReadFloor(hits, kDeck) == BerthProblem::kBump);
    hits = Floors(count, kDeck);
    hits[20].reset();
    CHECK(!ReadFloor(hits, kDeck));
    std::ranges::fill(hits | std::views::take(30), std::nullopt);
    CHECK(ReadFloor(hits, kDeck) == BerthProblem::kHole);
}

void TestBerthSurvey()
{
    // A result counts once it has come back the same three times.
    BerthSurvey survey;
    CHECK(!survey.Add(10.0f));
    CHECK(!survey.Add(10.0002f));
    CHECK(survey.Add(10.0f) == BerthSurvey::Result{ 10.0f });

    BerthSurvey settling;
    CHECK(!settling.Add(std::unexpected{ BerthProblem::kUnevenFloor }));
    CHECK(!settling.Add(std::unexpected{ BerthProblem::kUnevenFloor }));
    CHECK(!settling.Add(10.0f));
    CHECK(!settling.Add(10.01f));
    CHECK(!settling.Add(10.01f));
    CHECK(settling.Add(10.01f) == BerthSurvey::Result{ 10.01f });

    // The floor gets more time, because it may not have loaded yet.
    BerthSurvey loading;
    int         polls = 1;
    while (!loading.Add(std::unexpected{ BerthProblem::kNoFloor }) && polls < 100) {
        ++polls;
    }
    CHECK(polls == 20);
}

void TestBerthPassageways()
{
    constexpr std::uint32_t kLadder = 0x001033B2u;      // ShipLadder3x
    constexpr std::uint32_t kOtherDoor = 0x00000001u;   // any door that is not in the lists
    constexpr Vec3          kDoorMin{ -0.9f, -0.2f, 0.0f };
    constexpr Vec3          kDoorMax{ 0.9f, 0.2f, 2.6f };
    const DockingDoorPlace  door{ .pos = { 10.0f, -4.0f, 2.0f }, .yaw = 0.7f, .metersToOuterDoor = 4.60f };
    const auto              isCutOff = [&](std::uint32_t base, Vec3 at, Vec3 boundMin, Vec3 boundMax) {
        return IsCutOff(door, { base, door.At(at.x, at.y, at.z), boundMin, boundMax });
    };

    // The side doors of the first hab, and the one at its other end
    CHECK(isCutOff(kOtherDoor, { 4.0f, 3.5f, 0.0f }, kDoorMin, kDoorMax));
    CHECK(isCutOff(kOtherDoor, { 4.0f, -3.75f, 0.0f }, kDoorMin, kDoorMax));
    CHECK(!isCutOff(kOtherDoor, { 8.0f, 0.0f, 0.0f }, kDoorMin, kDoorMax));
    // Behind the docking door, on another deck, and a locker
    CHECK(!isCutOff(kOtherDoor, { -0.5f, 0.0f, 0.0f }, kDoorMin, kDoorMax));
    CHECK(!isCutOff(kOtherDoor, { 4.0f, 3.5f, 4.0f }, kDoorMin, kDoorMax));
    CHECK(!isCutOff(kOtherDoor, { 4.0f, 1.0f, 0.0f }, { -0.4f, -0.3f, 0.0f }, { 0.4f, 0.3f, 1.8f }));

    // A ladder in the way, also when it starts on the deck below, and one further in
    constexpr Vec3 kLadderMin{ -0.5f, -0.5f, 0.0f };
    constexpr Vec3 kLadderMax{ 0.5f, 0.5f, 7.0f };
    CHECK(isCutOff(kLadder, { 4.0f, 0.0f, 0.0f }, kLadderMin, kLadderMax));
    CHECK(isCutOff(kLadder, { 4.0f, 0.0f, -4.0f }, kLadderMin, kLadderMax));
    CHECK(!isCutOff(kLadder, { 4.0f, 0.0f, -8.0f }, kLadderMin, kLadderMax));
    CHECK(!isCutOff(kLadder, { 4.0f, 0.0f, 4.0f }, kLadderMin, kLadderMax));
    CHECK(!isCutOff(kLadder, { 8.0f, 0.0f, 0.0f }, kLadderMin, kLadderMax));
    CHECK(!isCutOff(kLadder, { 4.0f, 3.5f, 0.0f }, kLadderMin, kLadderMax));
    CHECK(isCutOff(kDoubleHatch, { 4.0f, 3.5f, 0.0f }, kLadderMin, kLadderMax));
}

void TestAirlockView()
{
    for (const auto side : { AirlockSide::kShip, AirlockSide::kStation }) {
        const auto  room = PlaceAirlock(side, { .pos = { 3.0f, 2.0f, 1.0f }, .yaw = -1.1f, .metersToOuterDoor = 4.75f }, 1.0f);
        const float along = side == AirlockSide::kShip ? 1.0f : -1.0f;
        const Vec3  eye = room.ToWorld({ 0.0f, -6.0f * along, 1.5f });
        const auto  towards = [&](const Vec3& point) {
            const Vec3  to{ point.x - eye.x, point.y - eye.y, point.z - eye.z };
            const float length = std::hypot(to.x, to.y, to.z);
            return Vec3{ to.x / length, to.y / length, to.z / length };
        };
        CHECK(IsLookingAtRoom(room, eye, towards(room.ToWorld({ 0.0f, 2.0f * along, 1.5f }))));
        CHECK(!IsLookingAtRoom(room, eye, towards(room.ToWorld({ 0.0f, -20.0f * along, 1.5f }))));
        CHECK(!IsLookingAtRoom(room, eye, towards(room.ToWorld({ 20.0f, -6.0f * along, 1.5f }))));
        CHECK(!IsLookingAtRoom(room, eye, {}));  // without a camera

        const Vec3 farEye = room.ToWorld({ 0.0f, -20.0f * along, 1.5f });
        CHECK(!IsLookingAtRoom(room, farEye, towards(room.ToWorld({ 0.0f, 2.0f * along, 1.5f }))));

        // Right in front of the outer door, 65 degrees to the side of the middle: the edge of the door is still in view.
        const Vec3 closeEye = room.ToWorld({ 0.0f, -1.6f * along, 1.5f });
        const auto lookTo = [&](float degrees) {
            const float radians = degrees * std::numbers::pi_v<float> / 180.0f;
            const Vec3  to = room.ToWorld({ std::sin(radians), -1.6f * along + std::cos(radians) * along, 1.5f });
            return Vec3{ to.x - closeEye.x, to.y - closeEye.y, to.z - closeEye.z };
        };
        CHECK(IsLookingAtRoom(room, closeEye, lookTo(0.0f)));
        CHECK(IsLookingAtRoom(room, closeEye, lookTo(65.0f)));
        CHECK(IsLookingAtRoom(room, closeEye, lookTo(-65.0f)));
        CHECK(!IsLookingAtRoom(room, closeEye, lookTo(180.0f)));
    }
}

void TestAirlockSteps()
{
    using enum AirlockStep;

    const AirlockFacts ready{ .isWanted = true, .isStowed = true, .player = PlayerPlace::kVessel };
    CHECK(NextAirlockStep(ready) == kMount);

    const auto with = [](AirlockFacts facts, auto change) {
        change(facts);
        return NextAirlockStep(facts);
    };
    CHECK(with(ready, [](AirlockFacts& facts) { facts.isWanted = false; }) == kNone);
    CHECK(with(ready, [](AirlockFacts& facts) { facts.isCrossing = true; }) == kNone);
    CHECK(with(ready, [](AirlockFacts& facts) { facts.isSaving = true; }) == kNone);
    CHECK(with(ready, [](AirlockFacts& facts) { facts.isBusy = true; }) == kNone);
    CHECK(with(ready, [](AirlockFacts& facts) { facts.isOccupied = true; }) == kNone);
    CHECK(with(ready, [](AirlockFacts& facts) { facts.player = PlayerPlace::kElsewhere; }) == kNone);
    CHECK(with(ready, [](AirlockFacts& facts) { facts.player = PlayerPlace::kChamber; }) == kNone);

    // Out, they stay through menus and while people walk through them.
    AirlockFacts out = ready;
    out.isStowed = false;
    out.isInPlace = true;
    CHECK(NextAirlockStep(out) == kNone);
    CHECK(with(out, [](AirlockFacts& facts) { facts.isBusy = facts.isOccupied = true; }) == kNone);
    // Undocked, switched off, or left somewhere by a save
    CHECK(with(out, [](AirlockFacts& facts) { facts.isWanted = false; }) == kStow);
    CHECK(with(out, [](AirlockFacts& facts) { facts.isInPlace = false; }) == kStow);
    CHECK(with(out, [](AirlockFacts& facts) { facts.isWanted = false; facts.player = PlayerPlace::kElsewhere; }) == kStow);
    // Never while that would leave the player in the chamber, or change the world under a save
    CHECK(with(out, [](AirlockFacts& facts) { facts.isWanted = false; facts.player = PlayerPlace::kChamber; }) == kNone);
    CHECK(with(out, [](AirlockFacts& facts) { facts.isWanted = false; facts.isCrossing = true; }) == kNone);
    CHECK(with(out, [](AirlockFacts& facts) { facts.isWanted = false; facts.isSaving = true; }) == kNone);
}

void TestAirlockDoors()
{
    using enum AirlockDoorAnswer;

    const auto with = [](AirlockDoorFacts facts, auto change) {
        change(facts);
        return AnswerAirlockDoor(facts);
    };

    const AirlockDoorFacts outer{ .isPlayer = true, .isDocked = true, .isReady = true, .leadsTo = AirlockSide::kStation };
    CHECK(AnswerAirlockDoor(outer) == kUse);
    CHECK(with(outer, [](AirlockDoorFacts& facts) { facts.isPlayer = false; }) == kRefuse);
    CHECK(with(outer, [](AirlockDoorFacts& facts) { facts.isMoving = true; }) == kRefuse);
    CHECK(with(outer, [](AirlockDoorFacts& facts) { facts.isReady = false; }) == kWait);
    CHECK(with(outer, [](AirlockDoorFacts& facts) { facts.isReady = facts.isDocked = false; }) == kRefuse);
    // From outside an open door just shuts. From inside it waits, because it would shut without going anywhere.
    CHECK(with(outer, [](AirlockDoorFacts& facts) { facts.isOpen = true; facts.isReady = false; }) == kUse);
    CHECK(with(outer, [](AirlockDoorFacts& facts) { facts.isOpen = facts.isInRoom = true; facts.isReady = false; }) == kWait);
    CHECK(with(outer, [](AirlockDoorFacts& facts) { facts.isOpen = facts.isInRoom = true; facts.isReady = facts.isDocked = false; }) == kUse);

    const AirlockDoorFacts inner{ .isPlayer = true, .isInner = true, .isDocked = true, .isReady = true,
        .leadsTo = AirlockSide::kStation, .cameFrom = AirlockSide::kShip };
    CHECK(AnswerAirlockDoor(inner) == kUse);
    CHECK(with(inner, [](AirlockDoorFacts& facts) { facts.isReady = false; }) == kWait);
    CHECK(with(inner, [](AirlockDoorFacts& facts) { facts.leadsTo = AirlockSide::kShip; }) == kRefuse);  // no turning back
    CHECK(with(inner, [](AirlockDoorFacts& facts) { facts.isMoving = true; }) == kRefuse);
    // The ship has undocked with the player in the chamber.
    CHECK(with(inner, [](AirlockDoorFacts& facts) { facts.isDocked = false; }) == kRefuse);
    CHECK(with(inner, [](AirlockDoorFacts& facts) { facts.isDocked = false; facts.leadsTo = AirlockSide::kShip; }) == kUse);
    CHECK(with(inner, [](AirlockDoorFacts& facts) {
        facts.isDocked = false;
        facts.leadsTo = AirlockSide::kShip;
        facts.cameFrom = AirlockSide::kStation;
    }) == kUse);
}

void TestAirlockDoorWait()
{
    // A vessel that loads gets its time, and a while after that for what is in it.
    CHECK(!HasWaitedEnough({ .msSincePress = 14'000.0 }));
    CHECK(HasWaitedEnough({ .msSincePress = 15'000.0 }));
    CHECK(!HasWaitedEnough({ .msSincePress = 9000.0, .msSinceLoading = 3900.0 }));
    CHECK(HasWaitedEnough({ .msSincePress = 9000.0, .msSinceLoading = 4000.0 }));

    // One that does not even start keeps nobody from the docking door for long. In the chamber there is none.
    CHECK(!HasWaitedEnough({ .isUnloaded = true, .msSincePress = 1400.0, .msSinceLoading = 1400.0 }));
    CHECK(HasWaitedEnough({ .isUnloaded = true, .msSincePress = 1500.0, .msSinceLoading = 1500.0 }));
    CHECK(!HasWaitedEnough({ .isInner = true, .isUnloaded = true, .msSincePress = 3900.0, .msSinceLoading = 3900.0 }));
    CHECK(HasWaitedEnough({ .isInner = true, .isUnloaded = true, .msSincePress = 4000.0, .msSinceLoading = 4000.0 }));
}
