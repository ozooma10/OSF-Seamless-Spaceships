#include "BayHullSearch.h"
#include "DoorwayMath.h"
#include "LandedApproach.h"
#include "ShipPolicy.h"
#include "TestHarness.h"

#include <cmath>

using namespace OSF::Seamless;
using OSF::Seamless::Tests::Near;

void TestDoorwayFrameAndSampling()
{
    // Door bounds from Starfield.esm for Taiyo Ship Bed 200 (ExLg) & Stroud Stability Pro (ExSm)
    const auto taiyoExt = GetShipDoorArchetypeGeometry(0x001721E1u);
    CHECK(taiyoExt.thinAxis == DoorThinAxis::kLocalY);
    CHECK(Near(taiyoExt.planeOffsetLocal, 0.570f));

    const auto stroudExt = GetShipDoorArchetypeGeometry(0x0016C025u);
    CHECK(stroudExt.thinAxis == DoorThinAxis::kLocalX);
    CHECK(Near(stroudExt.planeOffsetLocal, 0.639f));

    // Straight-through Taiyo doorway: leaf plane shifts +0.570 m along LocalY (+Y)
    DoorEndpoint epA{};
    epA.pos = { 0.0f, 0.0f, 0.0f };
    epA.rot = { 0.0f, 0.0f, 0.0f };
    epA.interiorSidePoint = { 0.0f, -2.0f, 0.0f };
    epA.archetype = taiyoExt;

    DoorEndpoint epB{};
    epB.pos = { 100.0f, 200.0f, 10.0f };
    epB.rot = { 0.0f, 0.0f, 0.0f };
    epB.interiorSidePoint = { 100.0f, 202.0f, 10.0f };
    epB.archetype = GetShipDoorArchetypeGeometry(0x001FCA00u);

    const auto frame = BuildDoorwayFrame(epA, epB);
    CHECK(frame.valid);
    CHECK(Near(frame.doorAPos.y, 0.570f));
    CHECK(Near(frame.doorBPos.y, 200.570f));
    CHECK(Near(frame.nAIn.x, 0.0f) && Near(frame.nAIn.y, -1.0f));
    CHECK(Near(frame.nAOut.x, 0.0f) && Near(frame.nAOut.y, 1.0f));
    CHECK(Near(frame.nBIn.x, 0.0f) && Near(frame.nBIn.y, 1.0f));
    CHECK(Near(frame.deltaYawRad, 0.0f));

    // Player standing 1.5 m on Cell A side of shifted leaf plane (y = 0.57 - 1.50 = -0.93), 0.3 m right
    const auto s1 = SamplePlayerAtDoorA(frame, Vec3{ 0.3f, -0.93f, 0.0f });
    CHECK(Near(s1.signedDist, 1.5f));
    CHECK(Near(s1.lateralOffset, 0.3f));

    // Player crossed 0.1 m past shifted leaf plane (y = 0.67)
    const auto s2 = SamplePlayerAtDoorA(frame, Vec3{ 0.0f, 0.67f, 0.0f });
    CHECK(Near(s2.signedDist, -0.1f));

    // Without a shared seam the crossing plane is already at the door.
    constexpr OpenBayDoors doors{ 1u, 2u };
    CHECK(doors.PlayerPress(1u, frame, { 0.0f, 0.57f, 0.0f }) == BayDoorPress::kKeepOpen);
    CHECK(doors.PlayerPress(1u, frame, { 0.0f, 0.0f, 0.0f }) == BayDoorPress::kClose);

    // Hatches and doors that are not in the table have no doorway, on either side
    for (const std::uint32_t baseFormId : { 0x00144F86u, 0x00144F85u, 0x00012345u }) {
        DoorEndpoint noDoorway = epA;
        noDoorway.archetype = GetShipDoorArchetypeGeometry(baseFormId);
        CHECK(!BuildDoorwayFrame(noDoorway, epB).valid);
        noDoorway = epB;
        noDoorway.archetype = GetShipDoorArchetypeGeometry(baseFormId);
        CHECK(!BuildDoorwayFrame(epA, noDoorway).valid);
    }
}

namespace
{
    constexpr float kPi = 3.14159265359f;

    // Simulate Stroud in medium slot 5 and the others in full slots 6 to 8.
    constexpr auto kInstalledHulls = [] {
        BayHullCatalog catalog;
        for (std::size_t i = 0; i < kHorizontalBayHulls.size(); ++i) {
            const auto& spec = kHorizontalBayHulls[i];
            if (spec.plugin == "stroudpremiumedition.esm") {
                catalog.baseFormIds[i] = 0xFD050000u | spec.localFormId;
            } else if (spec.plugin == "MatilijasAerospace.esm") {
                catalog.baseFormIds[i] = 0x06000000u | spec.localFormId;
            } else if (spec.plugin == "VaruunTechnicalInstituteShipHabs.esm") {
                catalog.baseFormIds[i] = 0x07000000u | spec.localFormId;
            } else if (spec.plugin == "dpaerospace.esm") {
                catalog.baseFormIds[i] = 0x08000000u | spec.localFormId;
            }
        }
        return catalog;
    }();

    struct HullCell
    {
        std::uint32_t refId;
        std::uint32_t baseId;
        Vec3          position;
        int           visits{};
    };

    constexpr auto kScanCell = [](HullCell& cell, Vec3 center, float radius, const auto& consider) {
        ++cell.visits;
        CHECK(radius <= 15.0f);
        const auto pos = cell.position;
        if (std::hypot(pos.x - center.x, pos.y - center.y, pos.z - center.z) <= radius) {
            consider(cell.refId, cell.baseId, pos);
        }
    };

    // Both sides of a walk-in bay, placed on the ship. Everything is in ship coordinates, x to starboard and y forward.
    struct BayDoorPair
    {
        std::uint32_t bayDoorBase;
        Vec3          bayDoor;
        float         bayDoorRot;
        std::uint32_t cabinDoorBase;
        Vec3          cabinDoor;
        float         cabinDoorRot;
        Vec2          intoCabin;
        Vec3          shipPos;
        float         shipRot;

        [[nodiscard]] Vec3 ToWorld(Vec3 onShip) const
        {
            const float c = std::cos(shipRot);
            const float s = std::sin(shipRot);
            return Vec3{ shipPos.x + onShip.x * c + onShip.y * s, shipPos.y - onShip.x * s + onShip.y * c, shipPos.z + onShip.z };
        }

        [[nodiscard]] DoorEndpoint Outside() const
        {
            DoorEndpoint door{};
            door.pos = ToWorld(bayDoor);
            door.rot.z = bayDoorRot + shipRot;
            door.interiorSidePoint = ToWorld(Vec3{ bayDoor.x - intoCabin.x * 2.0f, bayDoor.y - intoCabin.y * 2.0f, bayDoor.z });
            door.archetype = GetShipDoorArchetypeGeometry(bayDoorBase);
            return door;
        }

        [[nodiscard]] DoorEndpoint Inside() const
        {
            DoorEndpoint door{};
            door.pos = cabinDoor;
            door.rot.z = cabinDoorRot;
            door.interiorSidePoint = Vec3{ cabinDoor.x + intoCabin.x * 2.0f, cabinDoor.y + intoCabin.y * 2.0f, cabinDoor.z };
            door.archetype = GetShipDoorArchetypeGeometry(cabinDoorBase);
            return door;
        }

        [[nodiscard]] bool Align(DoorwayFrame& frame, bool boarding) const
        {
            frame = boarding ? BuildDoorwayFrame(Outside(), Inside()) : BuildDoorwayFrame(Inside(), Outside());
            return MoveFrameToSeam(frame, Outside(), cabinDoor, shipPos, shipRot, boarding);
        }
    };
}

void TestCrossingAtSeam()
{
    const Vec3 ship{ -915.095f, 1617.187f, -154.43f };

    // Taiyo Ship Bed 200 Fore as measured on a landed ship, a Stroud port bay, and a Nova cabin, whose door sits furthest in.
    const BayDoorPair bays[] = {
        { 0x001721E1u, { -0.02f, 16.23f, -4.75f }, 0.0f, 0x001FCA00u, { 0.0f, 15.39f, -4.75f }, kPi, { 0.0f, -1.0f }, ship, 1.58064f },
        { 0x0016C025u, { -4.20f, 8.0f, -1.25f }, kPi, 0x001FCA01u, { -3.50f, 8.0f, -1.20f }, 0.0f, { 1.0f, 0.0f }, ship, 0.65f },
        { 0x001721E1u, { 0.0f, -8.60f, -1.20f }, kPi, 0x001FCA01u, { 0.0f, -6.75f, -1.20f }, -0.5f * kPi, { 0.0f, 1.0f }, ship, -2.4f },
    };

    for (const auto& bay : bays) {
        const Vec2 intoCabin = bay.intoCabin;
        const Vec2 right{ intoCabin.y, -intoCabin.x };
        const bool  taiyo = bay.bayDoorBase == 0x001721E1u;
        const float floor = taiyo ? 0.09f : 0.01f;  // the raised end of the floor, on both sides
        const auto  seam = [&](float past, float side) {
            const float along = (taiyo ? 0.60f : 0.20f) + past;
            return Vec3{ bay.bayDoor.x + intoCabin.x * along + right.x * side,
                bay.bayDoor.y + intoCabin.y * along + right.y * side, bay.bayDoor.z + floor };
        };

        DoorwayFrame boarding{};
        CHECK(bay.Align(boarding, true));
        CHECK(boarding.atSeam);

        // Walk in along the measured floor of each bay with the ship rotated on the pad.
        const auto door = bay.Outside();
        const LandedApproach::Entrance entrance{ 1, 2, bay.bayDoorBase, door.pos, door.rot.z };
        LandedApproach path;
        CHECK(!path.WantsInterior(entrance, bay.ToWorld(seam(-10, 0.5f)), 0, false, false));
        CHECK(!path.WantsInterior(entrance, bay.ToWorld(seam(-9, 0.5f)), 100, false, false));
        CHECK(path.WantsInterior(entrance, bay.ToWorld(seam(-8, 0.5f)), 200, false, false));

        // Off-centre and just past the seam: the player stays at the same spot on the ship, looking the same way.
        const Vec3 inSeam = seam(0.08f, 0.55f);
        const Vec3 outside = bay.ToWorld(inSeam);
        const float headingOutside = 1.0f;
        CHECK(EvaluateWalkThroughStep(boarding, outside, DoorOpenState::kOpen, true, BaySide::kExterior).action == WalkThroughAction::kCommit);
        CHECK(EvaluateWalkThroughStep(boarding, bay.ToWorld(seam(-0.30f, 0.0f)), DoorOpenState::kOpen, true, BaySide::kExterior).action ==
              WalkThroughAction::kWait);
        // Between leaf and seam, too.
        CHECK(EvaluateWalkThroughStep(boarding, bay.ToWorld(seam(-0.60f, 0.0f)), DoorOpenState::kOpen, true, BaySide::kExterior).action ==
              WalkThroughAction::kWait);
        // A sprint catches the swinging door before reaching the seam. Clearing it must not commit the crossing early.
        const auto opening = [&](float past, float side) {
            return EvaluateWalkThroughStep(boarding, bay.ToWorld(seam(past, side)), DoorOpenState::kOpening, true, BaySide::kExterior).action;
        };
        CHECK(opening(-1.70f, 0.0f) == WalkThroughAction::kWait);
        CHECK(opening(-1.20f, 1.70f) == WalkThroughAction::kWait);
        CHECK(opening(-1.20f, 0.0f) == WalkThroughAction::kClearSwing);
        CHECK(opening(0.08f, 0.0f) == WalkThroughAction::kCommit);
        const auto inside = ComputeContinuousArrival(boarding, outside, headingOutside);
        CHECK(Near(inside.position.x, inSeam.x, 0.03f));
        CHECK(Near(inside.position.y, inSeam.y, 0.03f));
        CHECK(Near(inside.position.z, bay.cabinDoor.z + floor, 0.001f));
        CHECK(Near(WrapAnglePi(inside.heading + bay.shipRot - headingOutside), 0.0f, 0.01f));

        // A player who sinks over the last bit of the bay's floor is put back on it, and never arrives below the cabin's.
        const auto at = [&](float past, float height) {
            Vec3 pos = bay.ToWorld(seam(past, 0.4f));
            pos.z += height;
            return pos;
        };
        CHECK(HasSlippedUnderBayFloor(boarding, at(-0.30f, -0.09f)));
        CHECK(HasSlippedUnderBayFloor(boarding, at(0.05f, -0.45f)));
        CHECK(!HasSlippedUnderBayFloor(boarding, at(-0.30f, 0.0f)));
        CHECK(!HasSlippedUnderBayFloor(boarding, at(-0.30f, 0.60f)));
        CHECK(!HasSlippedUnderBayFloor(boarding, at(-0.60f, -0.05f)));  // on their way up the step
        CHECK(!HasSlippedUnderBayFloor(boarding, at(-0.30f, -2.0f)));
        CHECK(Near(ComputeContinuousArrival(boarding, at(0.08f, -0.45f), 0.0f).position.z, bay.cabinDoor.z + floor, 0.001f));

        // The camera makes the same move, wherever it is.
        const Vec3 camera = bay.ToWorld(seam(-2.5f, -0.8f));
        const auto cameraInside = TransformPointAcrossDoorway(boarding, camera);
        CHECK(cameraInside.valid);
        CHECK(Near(cameraInside.posB.x, seam(-2.5f, -0.8f).x, 0.03f));
        CHECK(Near(cameraInside.posB.y, seam(-2.5f, -0.8f).y, 0.03f));

        // The crossing starts just before the seam, but the player always arrives just past it.
        const DoorwayFrame walkBack = FlipDoorwayFrame(boarding);
        const auto         early = ComputeContinuousArrival(boarding, bay.ToWorld(seam(-0.018f, 0.55f)), 0.0f);
        CHECK(Near(SamplePlayerAtDoorA(walkBack, early.position).signedDist, 0.02f, 0.001f));
        CHECK(Near(SamplePlayerAtDoorA(walkBack, inside.position).signedDist, 0.08f, 0.001f));

        // The door behind the player stays passable until the camera is through as well, which trails them or looks back.
        const auto isClear = [&](float playerPast, float cameraPast) {
            return IsClearOfDoorLeaf(walkBack, bay.cabinDoor, seam(playerPast, 0.1f), seam(cameraPast, -0.3f));
        };
        CHECK(!isClear(1.0f, 1.0f));
        CHECK(!isClear(3.0f, -0.5f));
        CHECK(!isClear(3.0f, -3.0f));  // farther from the door than the leaf reaches, but on the other side of it
        CHECK(!isClear(3.5f, 1.0f));
        CHECK(isClear(5.0f, 3.0f));
        CHECK(isClear(3.0f, 5.5f));

        // Walking out in third person, the camera is still inside and then in the doorway when the player is through.
        const auto walkOut = FlipDoorwayFrame(walkBack);
        CHECK(IsBehindOuterWall(walkOut, seam(-0.10f, 0.55f)) == IsBehindOuterWall(boarding, seam(-0.10f, 0.55f)));
        const auto isBehindWall = [&](float cameraOut) { return IsBehindOuterWall(boarding, bay.ToWorld(seam(-cameraOut, 0.55f))); };
        CHECK(isBehindWall(-2.5f));
        CHECK(isBehindWall(0.0f));
        CHECK(isBehindWall(1.0f));
        CHECK(!isBehindWall(2.0f));
        CHECK(!IsBehindOuterWall(DoorwayFrame{}, seam(0.0f, 0.55f)));

        // Walking back out lands exactly where the player came from, and so does opening the door from inside.
        const Vec3 outsideAgain = bay.ToWorld(seam(-0.10f, 0.55f));
        const Vec3 leavingFrom = TransformPointAcrossDoorway(boarding, outsideAgain).posB;
        const auto back = ComputeContinuousArrival(walkBack, leavingFrom, inside.heading);
        CHECK(walkBack.atSeam);
        CHECK(Near(back.position.x, outsideAgain.x, 0.01f) && Near(back.position.y, outsideAgain.y, 0.01f));
        CHECK(Near(back.position.z, outsideAgain.z, 0.001f));
        CHECK(Near(WrapAnglePi(back.heading - headingOutside), 0.0f, 0.01f));
        DoorwayFrame leaving{};
        CHECK(bay.Align(leaving, false));
        CHECK(EvaluateWalkThroughStep(leaving, seam(1.20f, 0.0f), DoorOpenState::kOpening, true, BaySide::kInterior).action ==
              WalkThroughAction::kWait);
        const auto out = ComputeContinuousArrival(leaving, leavingFrom, inside.heading);
        CHECK(Near(out.position.x, outsideAgain.x, 0.01f) && Near(out.position.y, outsideAgain.y, 0.01f));

        // A press in the gap must leave both doors open. Once clear, the player can close the door on their side.
        const auto checkPress = [](OpenBayDoors doors, const DoorwayFrame& frame, Vec3 between, Vec3 beyond) {
            using enum BayDoorPress;
            CHECK(doors.PlayerPress(doors.nearDoor, frame, between) == kKeepOpen);
            CHECK(doors.PlayerPress(doors.farDoor, frame, between) == kKeepOpen);
            CHECK(doors.PlayerPress(doors.farDoor, frame, beyond) == kKeepOpen);
            CHECK(doors.PlayerPress(doors.nearDoor, frame, beyond) == kClose);
        };
        using enum OpenBayDoors::Phase;
        checkPress({ 1u, 2u, kBeforeCrossing }, boarding, at(-0.10f, 0.0f), at(-1.70f, 0.0f));
        checkPress({ 2u, 1u, kAfterCrossing }, walkBack, inside.position, seam(1.70f, 0.0f));
        checkPress({ 2u, 1u, kBeforeCrossing }, leaving, seam(0.10f, 0.0f), seam(1.70f, 0.0f));
        checkPress({ 1u, 2u, kAfterCrossing }, FlipDoorwayFrame(leaving), out.position, at(-1.70f, 0.0f));

        // A bay door that shuts behind the player leaves them well outside it.
        const Vec3 clear = MoveClearOfShutDoor(leaving, out.position);
        const Vec3 bayDoorWorld = bay.ToWorld(bay.bayDoor);
        CHECK(std::hypot(clear.x - bayDoorWorld.x, clear.y - bayDoorWorld.y) > 0.95f);

        // A door that has to shut at once first moves a player who stands in it back to their own side, and nobody else.
        const auto stepped = StepOutOfDoorway(boarding, at(-0.04f, 0.0f));
        CHECK(stepped.has_value());
        CHECK(Near(SamplePlayerAtDoorA(boarding, *stepped).signedDist, ShutDoorClearanceMeters(true), 0.001f));
        CHECK(Near(SamplePlayerAtDoorA(boarding, *stepped).lateralOffset, SamplePlayerAtDoorA(boarding, at(-0.04f, 0.0f)).lateralOffset, 0.001f));
        CHECK(StepOutOfDoorway(walkBack, inside.position).has_value());
        CHECK(!StepOutOfDoorway(boarding, at(-1.70f, 0.0f)));
        CHECK(!StepOutOfDoorway(boarding, bay.ToWorld(seam(-0.30f, 2.5f))));  // beside the door
        CHECK(!StepOutOfDoorway(boarding, bay.ToWorld(seam(4.0f, 0.4f))));    // behind the ship
        CHECK(!StepOutOfDoorway(DoorwayFrame{}, at(-0.04f, 0.0f)));
    }

    // Doors that do not meet on the ship keep their own planes.
    const auto rejects = [&](auto&& change) {
        BayDoorPair bay = bays[0];
        change(bay);
        DoorwayFrame frame{};
        const bool   moved = bay.Align(frame, true);
        const auto   plain = BuildDoorwayFrame(bay.Outside(), bay.Inside());
        return !moved && frame.valid && !frame.atSeam && Near(frame.doorAPos.x, plain.doorAPos.x) &&
               Near(frame.doorBPos.y, plain.doorBPos.y);
    };
    CHECK(rejects([](BayDoorPair& bay) { bay.cabinDoor.x += 0.4f; }));
    CHECK(rejects([](BayDoorPair& bay) { bay.cabinDoor.y -= 1.5f; }));
    CHECK(rejects([](BayDoorPair& bay) { bay.cabinDoor.y += 0.6f; }));
    CHECK(rejects([](BayDoorPair& bay) { bay.cabinDoorRot += 0.2f; }));
    CHECK(rejects([](BayDoorPair& bay) { bay.bayDoorBase = 0x000F009Du; }));

    // Look up each installed hull in both directions on a rotated ship, including Nova habs
    // (1.25 m deep) and Matilija habs (at the seam).
    using enum HorizontalBayHullKind;
    struct BayHullCase
    {
        std::uint32_t         hullBaseId;
        HorizontalBayHullKind expectedKind;
        Vec3                  bayDoorOnShip;
        float                 bayDoorRot;
        Vec3                  cabinDoor;
        float                 cabinDoorRot;
        Vec2                  intoCabin;
        float                 expectedSeamOffset;
        float                 expectedSeamCoord;  // along Y in ship coordinates
    };
    const BayHullCase hullCases[] = {
        // Taiyo Ship Bed 200 Fore (-3.40 -> -4.00) and Aft (+3.40 -> +4.00), each paired with a Nova hab
        { 0x00224812u, kOpenDoorway,
            { 0.0f, -3.40f, -1.20f }, 0.0f, { 0.0f, -5.25f, -1.25f }, 0.0f, { 0.0f, -1.0f }, -0.60f, -4.00f },
        { 0x00224808u, kOpenDoorway,
            { 0.0f, 3.40f, -1.20f }, kPi, { 0.0f, 5.25f, -1.25f }, kPi, { 0.0f, 1.0f }, -0.60f, 4.00f },
        // Stroud SPE 134LSE Bay A Fore (-7.20 -> -8.00) paired with a Nova hab (door 1.25 m past seam at -9.25)
        { 0xFD053BB9u, kUncutInteriorWall,
            { 0.0f, -7.20f, -1.25f }, 0.0f, { 0.0f, -9.25f, -1.25f }, 0.0f, { 0.0f, -1.0f }, -0.80f, -8.00f },
        // Stroud SPE 134LSE Bay A Aft (+7.20 -> +8.00) paired with a Stroud hab (door 0.25 m past seam at +8.25)
        { 0xFD050B51u, kUncutInteriorWall,
            { 0.0f, 7.20f, -1.25f }, kPi, { 0.0f, 8.25f, -1.25f }, kPi, { 0.0f, 1.0f }, -0.80f, 8.00f },
        // Matilija LB500 Fore and Aft and MT54 (±3.40 -> ±4.00), each paired with a Matilija hab (door right at the seam)
        { 0x06001C4Cu, kOpenDoorway,
            { 0.0f, -3.40f, -1.20f }, 0.0f, { 0.0f, -4.00f, -1.25f }, 0.0f, { 0.0f, -1.0f }, -0.60f, -4.00f },
        { 0x06001C4Bu, kOpenDoorway,
            { 0.0f, 3.40f, -1.20f }, kPi, { 0.0f, 4.00f, -1.25f }, kPi, { 0.0f, 1.0f }, -0.60f, 4.00f },
        { 0x06000882u, kOpenDoorway,
            { 0.0f, 3.40f, -1.20f }, kPi, { 0.0f, 4.00f, -1.25f }, kPi, { 0.0f, 1.0f }, -0.60f, 4.00f },
        // Matilija RVB1000 lower Fore door (-11.75, z=+2.25 -> -12.00) paired with a Matilija hab (door right at -12.00)
        { 0x06002A5Cu, kOpenDoorway,
            { 0.0f, -11.75f, 2.25f }, 0.0f, { 0.0f, -12.00f, 2.25f }, 0.0f, { 0.0f, -1.0f }, -0.25f, -12.00f },
        { 0x06002A5Cu, kOpenDoorway,
            { 0.0f, 11.75f, 5.75f }, kPi, { 0.0f, 12.00f, 5.75f }, kPi, { 0.0f, 1.0f }, -0.25f, 12.00f },
        { 0x060033B7u, kOpenDoorway,
            { 0.0f, -11.75f, 2.20f }, 0.0f, { 0.0f, -12.00f, 2.25f }, 0.0f, { 0.0f, -1.0f }, -0.25f, -12.00f },
        // Matilija LVB1000 upper Aft door (+11.70, z=+5.75 -> +12.00) paired with a Matilija hab (door right at +12.00)
        { 0x060033B7u, kOpenDoorway,
            { 0.0f, 11.70f, 5.75f }, kPi, { 0.0f, 12.00f, 5.75f }, kPi, { 0.0f, 1.0f }, -0.30f, 12.00f },
        // DP Aerospace Rev8 Hab (-7.40 -> -8.00) paired with a Nova hab
        { 0x0800368Au, kOpenDoorway,
            { 0.0f, -7.40f, -1.20f }, 0.0f, { 0.0f, -9.25f, -1.25f }, 0.0f, { 0.0f, -1.0f }, -0.60f, -8.00f },
        // Matilija LB750 / CLB30 Aft (+7.375 -> +8.00) matches its uncut interior wall at halfExtent 8.0 m
        { 0x060020EBu, kUncutInteriorWall,
            { 0.0f, 7.375f, -1.30f }, kPi, { 0.0f, 8.25f, -1.25f }, kPi, { 0.0f, 1.0f }, -0.625f, 8.00f },
        { 0x06000F54u, kUncutInteriorWall,
            { 0.0f, -7.40f, -1.20f }, 0.0f, { 0.0f, -8.25f, -1.25f }, 0.0f, { 0.0f, -1.0f }, -0.60f, -8.00f },
    };
    for (const auto& tc : hullCases) {
        BayDoorPair bay{
            0x001721E1u, tc.bayDoorOnShip, tc.bayDoorRot,
            0x001FCA00u, tc.cabinDoor, tc.cabinDoorRot,
            tc.intoCabin, ship, 1.123f
        };
        for (const bool boarding : { true, false }) {
            DoorEndpoint outside = bay.Outside();
            DoorwayFrame frame = boarding ? BuildDoorwayFrame(outside, bay.Inside()) : BuildDoorwayFrame(bay.Inside(), outside);
            CHECK(frame.valid);
            const Vec2 bayToCabin = boarding ? frame.nAOut : Vec2{ -frame.nBIn.x, -frame.nBIn.y };
            HullCell cell{ 42u, tc.hullBaseId, ship };
            const auto hull = FindMatchingBayHull(kInstalledHulls, outside, bayToCabin, &cell, &cell, &cell, kScanCell);
            CHECK(cell.visits == 1);
            CHECK(hull.has_value());
            if (!hull) {
                continue;
            }
            CHECK(hull->refFormId == 42u && hull->kind == tc.expectedKind);
            CHECK(Near(hull->seamOffsetLocal, tc.expectedSeamOffset, 0.002f));
            outside.archetype.seamOffsetLocal = hull->seamOffsetLocal;
            CHECK(MoveFrameToSeam(frame, outside, tc.cabinDoor, ship, bay.shipRot, boarding));
            CHECK(frame.atSeam);
            const Vec3 seamInside = boarding ? frame.doorBPos : frame.doorAPos;
            CHECK(Near(seamInside.x, 0.0f, 0.01f));
            CHECK(Near(seamInside.y, tc.expectedSeamCoord, 0.01f));
        }
    }

    // Hull matching rejects misaligned, out-of-height, or distant hulls (e.g. a nearby ship)
    {
        BayDoorPair bay{
            0x001721E1u, { 0.0f, -11.75f, 2.25f }, 0.0f,
            0x001FCA00u, { 0.0f, -12.00f, 2.25f }, 0.0f,
            { 0.0f, -1.0f }, ship, 0.45f
        };
        const DoorEndpoint outside = bay.Outside();
        const DoorwayFrame frame = BuildDoorwayFrame(outside, bay.Inside());
        CHECK(!ComputeBayHullSeamOffset(outside, frame.nAOut, bay.ToWorld({ 1.0f, 0.0f, 0.0f }), 12.0f, 0.0f, 7.0f).has_value());
        CHECK(!ComputeBayHullSeamOffset(outside, frame.nAOut, bay.ToWorld({ 0.0f, 0.0f, 5.0f }), 12.0f, 0.0f, 7.0f).has_value());
        CHECK(!ComputeBayHullSeamOffset(outside, frame.nAOut, bay.ToWorld({ 0.0f, -15.0f, 0.0f }), 12.0f, 0.0f, 7.0f).has_value());
        CHECK(!ComputeBayHullSeamOffset(outside, frame.nAOut, bay.ToWorld({ 0.0f, 0.0f, 0.0f }), 8.0f, 0.0f, 7.0f).has_value());
    }
}

void TestBayHullSearch()
{
    const DoorEndpoint door{
        .pos = { 0.0f, -7.2f, -1.25f },
        .archetype = GetShipDoorArchetypeGeometry(0x001721E1u)
    };
    const auto find = [&](HullCell* outside, HullCell* ship, HullCell* persistent) {
        return FindMatchingBayHull(kInstalledHulls, door, { 0.0f, -1.0f }, outside, ship, persistent, kScanCell);
    };

    // Even repeated misses must stay within the three cells. An unrelated base, a hull
    // one metre to the side and a hull outside the search radius cannot own this door.
    HullCell outside{ 1u, 0x0900368Au, {} };
    HullCell ship{ 2u, 0x0800368Au, { 1.0f, 0.0f, 0.0f } };
    HullCell persistent{ 3u, 0x0800368Au, { 0.0f, 100.0f, 0.0f } };
    for (int i = 0; i < 100; ++i) {
        CHECK(!find(&outside, &ship, &persistent));
    }
    CHECK(outside.visits == 100 && ship.visits == 100 && persistent.visits == 100);
    CHECK(!find(nullptr, nullptr, nullptr));

    // A ship across a cell boundary can supply the only hull. Missing and aliased
    // cells require no extra visits. A later, closer hull of the same kind wins.
    ship.position = {};
    auto match = find(nullptr, &ship, &ship);
    CHECK(ship.visits == 101);
    CHECK(match && match->refFormId == ship.refId && Near(match->seamOffsetLocal, -0.80f));
    persistent.position = { 0.0f, -0.2f, 0.0f };
    match = find(&outside, &ship, &persistent);
    CHECK(match && match->refFormId == persistent.refId && Near(match->seamOffsetLocal, -1.0f));

    // An uncut Matilija interior always takes priority in either visit order.
    outside.baseId = 0x060020EDu;
    for (const auto& result : { find(&outside, &ship, &persistent), find(&persistent, &ship, &outside) }) {
        CHECK(result && result->kind == HorizontalBayHullKind::kUncutInteriorWall && result->refFormId == outside.refId);
    }

    // Stability Pro hulls resolve from the persistent cell alone, Stroud's own and the Va'ruun Technical Institute's.
    struct StabilityProCase
    {
        std::uint32_t hullBaseId;
        float         doorX;  // along the way out of the bay
        float         doorRot;
    };
    const StabilityProCase stabilityProCases[] = {
        { 0x001A1D8Eu, -3.8f, 0.0f },
        { 0x001A1D8Fu, 3.8f, kPi },
        { 0x0700AA8Du, -3.8f, 0.0f },
        { 0x0700AA8Bu, 3.8f, kPi },
    };
    for (const auto& tc : stabilityProCases) {
        const DoorEndpoint bayDoor{
            .pos = { tc.doorX, 0.0f, -1.25f },
            .rot = { 0.0f, 0.0f, tc.doorRot },
            .archetype = GetShipDoorArchetypeGeometry(0x0016C025u)
        };
        HullCell shell{ 4u, tc.hullBaseId, {} };
        match = FindMatchingBayHull(kInstalledHulls, bayDoor, { tc.doorX, 0.0f }, &ship, &ship, &shell, kScanCell);
        CHECK(match && match->refFormId == shell.refId && match->kind == HorizontalBayHullKind::kUncutOuterShell &&
              Near(match->seamOffsetLocal, -0.20f));
        CHECK(shell.visits == 1);
    }
}

void TestWalkThroughStepAndContinuousArrival()
{
    using enum BaySide;
    DoorEndpoint      epA{};
    epA.pos = { 0.0f, 0.0f, 0.0f };
    epA.interiorSidePoint = { 0.0f, -2.0f, 0.0f };
    epA.archetype = GetShipDoorArchetypeGeometry(0x001721E1u);

    DoorEndpoint epB{};
    epB.pos = { 50.0f, 60.0f, 5.0f };
    epB.interiorSidePoint = { 50.0f, 62.0f, 5.0f };
    epB.archetype = GetShipDoorArchetypeGeometry(0x001FCA00u);

    const auto frame = BuildDoorwayFrame(epA, epB);
    CHECK(frame.valid);

    // Waiting while standing 1.2 m back from shifted leaf plane (y = 0.57 - 1.2 = -0.63)
    auto step = EvaluateWalkThroughStep(frame, Vec3{ 0.0f, -0.63f, 0.0f }, DoorOpenState::kOpen, true, kExterior);
    CHECK(step.action == WalkThroughAction::kWait);

    // Commit when crossing shifted leaf plane (y = 0.58) while open & ready
    step = EvaluateWalkThroughStep(frame, Vec3{ 0.15f, 0.58f, 0.0f }, DoorOpenState::kOpen, true, kExterior);
    CHECK(step.action == WalkThroughAction::kCommit);

    // Fail-closed cancel if destination is not ready (e.g. async ship mount failed/timed out)
    step = EvaluateWalkThroughStep(frame, Vec3{ 0.0f, 0.58f, 0.0f }, DoorOpenState::kOpen, false, kExterior);
    CHECK(step.action == WalkThroughAction::kCancelAndCloseDoor);
    CHECK(step.reason == WalkThroughCancelReason::kDestinationNotReady);

    // Backing out before crossing closes the exterior door sooner than the interior one.
    step = EvaluateWalkThroughStep(frame, Vec3{ 0.0f, -5.0f, 0.0f }, DoorOpenState::kOpen, true, kExterior);
    CHECK(step.action == WalkThroughAction::kWait);
    step = EvaluateWalkThroughStep(frame, Vec3{ 0.0f, -6.0f, 0.0f }, DoorOpenState::kOpen, true, kExterior);
    CHECK(step.reason == WalkThroughCancelReason::kPlayerWalkedAway);
    step = EvaluateWalkThroughStep(frame, Vec3{ 0.0f, -28.0f, 0.0f }, DoorOpenState::kOpen, true, kInterior);
    CHECK(step.action == WalkThroughAction::kWait);
    step = EvaluateWalkThroughStep(frame, Vec3{ 0.0f, -31.0f, 0.0f }, DoorOpenState::kOpen, true, kInterior);
    CHECK(step.action == WalkThroughAction::kCancelAndCloseDoor);
    CHECK(step.reason == WalkThroughCancelReason::kPlayerWalkedAway);

    // External door closure cancels without re-closing
    step = EvaluateWalkThroughStep(frame, Vec3{ 0.0f, -1.0f, 0.0f }, DoorOpenState::kClosed, true, kExterior);
    CHECK(step.action == WalkThroughAction::kCancelKeepDoorState);
    CHECK(step.reason == WalkThroughCancelReason::kDoorClosedByExternal);

    // Doors without a known seam cross from leaf plane to leaf plane (60.57), keeping the offset from the plane
    const auto arrOpen = ComputeContinuousArrival(frame, Vec3{ 0.90f, 0.670f, 0.0f }, 0.2f);
    CHECK(Near(arrOpen.position.x, 50.90f));
    CHECK(Near(arrOpen.position.y, 60.670f));
    CHECK(Near(arrOpen.position.z, 5.0f));
    CHECK(Near(arrOpen.heading, WrapAngle2Pi(0.2f + frame.deltaYawRad)));

    // Clipped into the floor on one side must not mean arriving below it on the other
    CHECK(Near(ComputeContinuousArrival(frame, Vec3{ 0.0f, 0.570f, -1.0f }, 0.0f).position.z, 5.0f));
    CHECK(!HasSlippedUnderBayFloor(frame, Vec3{ 0.0f, 0.90f, -0.2f }));  // nothing is known about this door's floor

    // A shut Door B pushes the arrival clear of its leaf, and leaves one that is already clear alone
    CHECK(Near(MoveClearOfShutDoor(frame, arrOpen.position).y, 61.020f));
    CHECK(Near(MoveClearOfShutDoor(frame, arrOpen.position).x, 50.90f));
    CHECK(Near(MoveClearOfShutDoor(frame, Vec3{ 50.0f, 62.0f, 5.0f }).y, 62.0f));
}

void TestArrivalDoorAutoCloseAndCameraTransform()
{
    const Vec3        doorB{ 10.0f, 20.0f, 0.0f };

    // Too early (below minOpenMs)
    CHECK(!ShouldAutoCloseArrivalDoor(doorB, { 10.0f, 51.0f, 0.0f }, 500.0, BaySide::kExterior));
    CHECK(!ShouldAutoCloseArrivalDoor(doorB, { 10.0f, 25.9f, 0.0f }, 15000.0, BaySide::kExterior));
    CHECK(ShouldAutoCloseArrivalDoor(doorB, { 10.0f, 26.0f, 0.0f }, 2000.0, BaySide::kExterior));
    CHECK(!ShouldAutoCloseArrivalDoor(doorB, { 10.0f, 45.0f, 0.0f }, 60000.0, BaySide::kInterior));
    CHECK(ShouldAutoCloseArrivalDoor(doorB, { 10.0f, 51.0f, 0.0f }, 2000.0, BaySide::kInterior));

    // Camera transform across doorway (zero-offset endpoints)
    DoorEndpoint epA{};
    epA.archetype.thinAxis = DoorThinAxis::kLocalY;
    epA.pos = { 0.0f, 0.0f, 0.0f };
    epA.interiorSidePoint = { 0.0f, -2.0f, 0.0f };
    DoorEndpoint epB{};
    epB.archetype.thinAxis = DoorThinAxis::kLocalY;
    epB.pos = { 10.0f, 20.0f, 3.0f };
    epB.interiorSidePoint = { 10.0f, 22.0f, 3.0f };
    const auto frame = BuildDoorwayFrame(epA, epB);
    const auto camB = TransformPointAcrossDoorway(frame, Vec3{ 0.5f, -1.0f, 1.5f });
    CHECK(camB.valid);
    CHECK(Near(camB.posB.x, 10.5f));
    CHECK(Near(camB.posB.y, 19.0f));
    CHECK(Near(camB.posB.z, 4.5f));

    // Bidirectional horizontal return walk: FlipDoorwayFrame + EvaluateArrivalDoorReturnWalk
    {
        const auto flipped = FlipDoorwayFrame(frame);
        CHECK(flipped.valid);
        CHECK(Near(flipped.doorAPos.x, 10.0f) && Near(flipped.doorAPos.y, 20.0f));
        CHECK(Near(flipped.doorBPos.x, 0.0f) && Near(flipped.doorBPos.y, 0.0f));
        CHECK(Near(flipped.nAIn.x, 0.0f) && Near(flipped.nAIn.y, 1.0f));
        CHECK(Near(flipped.nBIn.x, 0.0f) && Near(flipped.nBIn.y, -1.0f));

        // Right after arrival (y = 20.22, elapsed = 100 ms): must NOT arm or bounce
        auto ret = EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 20.22f, 3.0f }, DoorOpenState::kOpen, true, 100.0, false);
        CHECK(!ret.armed && !ret.commit);

        // Step clear past 0.45 m into Cell B (y = 20.60): arms without committing
        ret = EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 20.60f, 3.0f }, DoorOpenState::kOpen, true, 200.0, false);
        CHECK(ret.armed && !ret.commit);

        // Turn around and cross back through open Door B (y = 20.01 <= 0.02): commits reverse crossing!
        ret = EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 20.01f, 3.0f }, DoorOpenState::kOpen, true, 1200.0, true);
        CHECK(ret.armed && ret.commit);

        // Closed Door B (state=3) or unready destination must NOT commit
        CHECK(!EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 20.01f, 3.0f }, DoorOpenState::kClosed, true, 1200.0, true).commit);
        CHECK(!EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 20.01f, 3.0f }, DoorOpenState::kOpen, false, 1200.0, true).commit);

        // Turning straight back crosses too, without ever arming, once it is clearly more than settling
        CHECK(!EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 19.95f, 3.0f }, DoorOpenState::kOpen, true, 300.0, false).commit);
        CHECK(EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 19.88f, 3.0f }, DoorOpenState::kOpen, true, 300.0, false).commit);
        CHECK(!EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 19.88f, 3.0f }, DoorOpenState::kOpen, false, 300.0, false).commit);

        // Nobody turns around that fast: the arrival itself pushed the player back
        CHECK(!EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 19.88f, 3.0f }, DoorOpenState::kOpen, true, 112.0, false).commit);
        CHECK(!EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.3f, 19.54f, 3.0f }, DoorOpenState::kOpen, true, 8.0, true).commit);

        // Lateral continuity on reverse arrival: standing 0.3 m East in Cell B arrives 0.3 m East in Cell A!
        const auto revArr = ComputeContinuousArrival(flipped, Vec3{ 10.3f, 20.00f, 3.0f }, 3.14159f);
        CHECK(Near(revArr.position.x, 0.3f));
        CHECK(Near(revArr.position.y, 0.0f));
        CHECK(Near(revArr.position.z, 0.0f));

        // Settling at +0.22 m for >= 600 ms also arms return walk so peeking and stepping back works
        ret = EvaluateArrivalDoorReturnWalk(flipped, Vec3{ 10.0f, 20.22f, 3.0f }, DoorOpenState::kOpen, true, 700.0, false);
        CHECK(ret.armed && !ret.commit);
    }

    // A quarter turn to the right takes north to east and leaves the height alone
    const Vec3 turned = RotateVelocityXY(Vec3{ 0.0f, 2.0f, 3.5f }, 1.57079632679f);
    CHECK(Near(turned.x, 2.0f) && Near(turned.y, 0.0f) && Near(turned.z, 3.5f));
}

void TestCompanionEntrance()
{
    constexpr double kFrameMs = 20.0;
    constexpr Vec3   kCrossing{ 10.0f, 20.0f, 1.0f };
    constexpr Vec3   kNorth{ 0.0f, 1.0f, 0.0f };
    constexpr Vec3   kSouth{ 0.0f, -1.0f, 0.0f };
    const auto       metersIn = [&](float meters) { return Vec3{ kCrossing.x, kCrossing.y + meters, kCrossing.z }; };
    const auto       eyes = [](Vec3 player, float metersBehind) {
        return Vec3{ player.x, player.y - metersBehind, player.z + 1.7f };
    };
    // Walks north at 2 m/s and returns how far in the player is when the companions come in.
    const auto walkIn = [&](CompanionEntrance& entrance, float cameraMeters, Vec3 viewDir) {
        for (float meters = 0.0f; meters < 100.0f; meters += 0.04f) {
            if (entrance.Advance(kFrameMs, metersIn(meters), eyes(metersIn(meters), cameraMeters), viewDir)) {
                return meters;
            }
        }
        return -1.0f;
    };

    // They come in clear of the doorway, behind the player and behind the camera, and face the player.
    for (const float cameraMeters : { 0.0f, 2.7f }) {
        CompanionEntrance entrance{ kCrossing };
        const float       meters = walkIn(entrance, cameraMeters, kNorth);
        const auto        place = entrance.Place(metersIn(meters));
        const float       spot = place.position.y - kCrossing.y;
        CHECK(meters > 0.0f && meters < 7.0f);
        CHECK(spot >= 2.5f && spot < 2.6f);
        CHECK(Near(place.metersFromPlayer, meters - spot) && place.metersFromPlayer >= 1.3f);
        CHECK(spot <= meters - cameraMeters - 1.0f);
        CHECK(Near(place.yaw, 0.0f));
    }

    // Nobody appears in view while the player looks back at the doorway, but they do not wait forever.
    CompanionEntrance lookingBack{ kCrossing };
    CHECK(Near(walkIn(lookingBack, 0.0f, kSouth), 20.0f, 0.1f));

    // Looking at the ceiling from close by does not hide someone's head.
    CompanionEntrance lookingUp{ kCrossing };
    CHECK(!lookingUp.Advance(kFrameMs, metersIn(2.5f), eyes(metersIn(2.5f), 0.0f), kNorth));
    CHECK(!lookingUp.Advance(kFrameMs, metersIn(4.0f), eyes(metersIn(4.0f), 0.0f), Vec3{ 0.0f, 0.1f, 0.995f }));

    // Someone who stops in the doorway gets them on the side away from it, where there is a floor. The game puts them behind
    // the direction it is given.
    CompanionEntrance stopped{ kCrossing };
    const Vec3        inDoorway = metersIn(0.5f);
    int               frames = 1;
    while (frames < 10000 && !stopped.Advance(kFrameMs, inDoorway, eyes(inDoorway, 0.0f), kNorth)) {
        ++frames;
    }
    CHECK(frames == 500);
    const auto beside = stopped.Place(inDoorway);
    CHECK(Near(beside.position.y, inDoorway.y) && beside.metersFromPlayer == 0.0f);
    CHECK(Near(YawToForward2D(beside.yaw).y, -1.0f));

    // The same goes for someone who has come back to that very spot.
    CompanionEntrance cameBack{ kCrossing };
    CHECK(!cameBack.Advance(kFrameMs, metersIn(3.0f), eyes(metersIn(3.0f), 0.0f), kNorth));
    CHECK(cameBack.Place(metersIn(2.5f)).metersFromPlayer == 0.0f);

    // Beside a ladder hatch they come in away from the hole, also at a player who has not moved since the climb. The game
    // changes cells right there, so that spot alone gives no direction.
    constexpr Vec3 kHatch{ -0.53f, -8.45f, -0.62f };
    constexpr Vec3 kBesideHatch{ -0.87f, -9.34f, -0.55f };
    constexpr Vec3 kSteppedOff{ -0.53f, -7.45f, -0.62f };
    const auto     behind = [](const CompanionEntrance::Placement& place) {
        const Vec2 facing = YawToForward2D(place.yaw);
        return Vec2{ -facing.x, -facing.y };
    };
    CHECK(Near(behind(CompanionEntrance{ kHatch, kBesideHatch }.Place(kSteppedOff)).y, 1.0f));

    // At the foot the player stands between the middle of the hatch and the rungs. They come in where the game would put them.
    constexpr Vec3 kFootHatch{ -923.56f, 1617.78f, -159.23f };
    constexpr Vec3 kBesideFoot{ -921.97f, 1617.77f, -159.23f };
    for (const float metersToRungs : { 0.0f, 0.22f }) {
        const Vec3 atFoot{ kFootHatch.x, kFootHatch.y - metersToRungs, kFootHatch.z };
        CHECK(behind(CompanionEntrance{ kFootHatch, kBesideFoot }.Place(atFoot)).x > 0.99f);
    }
}

void TestShipDoorAnimGraphRedirect()
{
    CHECK(ResolveRedirectedShipDoorGraphPath("AnimTextData\\Tables\\Graphs\\SimpleOpenClose01_Load.agx") != nullptr);
    CHECK(ResolveRedirectedShipDoorGraphPath("animtextdata/tables/graphs/SIMPLEOPENCLOSE07_LOAD.AGX") != nullptr);
    CHECK(ResolveRedirectedShipDoorGraphPath("AnimTextData\\Tables\\Graphs\\SimpleOpenClose01.agx") == nullptr);
    CHECK(ResolveRedirectedShipDoorGraphPath("AnimTextData\\Tables\\Graphs\\DockingDoor01_Load.agx") == nullptr);
    CHECK(ResolveRedirectedShipDoorGraphPath(nullptr) == nullptr);
}
