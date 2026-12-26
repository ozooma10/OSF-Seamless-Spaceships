#include "HatchPolicy.h"
#include "TestHarness.h"

#include <filesystem>

using namespace OSF::Seamless;

void TestHatchPartsAndHulls()
{
    // Only the two hatches of a landing bay belong together. Nobody climbs through those of docked ships.
    CHECK(IsLandingHatchPair(0x00144F86u, 0x00144F85u) && IsLandingHatchPair(0x00144F85u, 0x00144F86u));
    CHECK(!IsLandingHatchPair(0x00144F85u, 0x00144F85u) && !IsLandingHatchPair(0x00144F86u, 0x00144F86u));
    CHECK(!IsLandingHatchPair(0x00009CF4u, 0x00205AA6u) && !IsLandingHatchPair(0x00144F86u, 0x00205AA6u));

    // Between docked ships the lid in the ceiling swings up and the one in the floor slides aside.
    const auto* const ceiling = FindDockingHatchParts(0x00009CF4u);
    const auto* const floor = FindDockingHatchParts(0x00205AA6u);
    CHECK(ceiling && ceiling->hinge && ceiling->hasClip && !ceiling->lid.empty());
    CHECK(floor && !floor->hinge && floor->hasClip && !floor->lid.empty() && !floor->latch.empty());
    // A docking door in a wall has nothing but more wall behind it, and the ladder hatches open in their own way.
    CHECK(!FindDockingHatchParts(0x00169FABu) && !FindDockingHatchParts(0u));
    CHECK(!FindDockingHatchParts(0x00144F86u) && !FindDockingHatchParts(0x00144F85u));
    CHECK(!GetHatchParts(false).hasClip && !GetHatchParts(true).hasClip);

    // There is a climb at both hatches of a bay and up to a docking hatch in the ceiling, as far as the settings allow it.
    constexpr ShipTransitionConfig kAllOn{};
    CHECK(HasHatchClimb(0x00144F86u, true, kAllOn) && HasHatchClimb(0x00144F85u, true, kAllOn) && HasHatchClimb(0x00009CF4u, true, kAllOn));
    CHECK(!HasHatchClimb(0x00205AA6u, true, kAllOn) && !HasHatchClimb(0x00169FABu, true, kAllOn) && !HasHatchClimb(0u, true, kAllOn));
    CHECK(!HasHatchClimb(0x00144F86u, false, kAllOn) && !HasHatchClimb(0x00009CF4u, false, kAllOn));
    CHECK(!HasHatchClimb(0x00144F86u, true, { .ladderHatchClimb = false }) && !HasHatchClimb(0x00009CF4u, true, { .ladderHatchClimb = false }));
    CHECK(!HasHatchClimb(0x00144F86u, true, { .landedEnabled = false }) && HasHatchClimb(0x00009CF4u, true, { .landedEnabled = false }));
    CHECK(HasHatchClimb(0x00144F86u, true, { .dockedEnabled = false }) && !HasHatchClimb(0x00009CF4u, true, { .dockedEnabled = false }));

    // The plug above the opening, but not the bay's own one, which the game takes away itself
    for (const std::uint32_t plugId : { 0x0004FBC0u, 0x00231E9Du, 0x00231E18u, 0x00237E5Cu, 0x00223F5Bu, 0x0002C701u, 0x0002C731u,
             0x0002C733u, 0x0018A8A7u, 0x00231AC7u, 0x0031608Fu, 0x0014ACB9u, 0x001DE454u, 0x002A084Du }) {
        CHECK(IsRoomBottomPlug(plugId));
    }
    CHECK(!IsRoomBottomPlug(0u) && !IsRoomBottomPlug(0x00055DD9u) && !IsRoomBottomPlug(0x00144F86u));

    // Nova and Hopetech rooms have a hatch lip in the planes of the floor inside. The bays below them do not.
    CHECK(IsRoomHullWithHatchLip(0x00059B25u) && IsRoomHullWithHatchLip(0x00030210u));
    CHECK(!IsRoomHullWithHatchLip(0x00059B2Cu) && !IsRoomHullWithHatchLip(0x00030211u) && !IsRoomHullWithHatchLip(0u));

    // Each hull is found, and only the one of the Hope 4 has a roof that can be seen across the opening
    for (const std::uint32_t hullId : { 0x00030211u, 0x0023BBD6u, 0x00239315u, 0x00059B2Cu, 0x0005C760u }) {
        const auto hull = FindBayHull(hullId);
        CHECK(hull && hull->baseFormId == hullId);
        CHECK(hull && hull->roof[0].empty() == (hullId != 0x00059B2Cu));
        CHECK(hull && hull->collision.empty() == (hullId == 0x0005C760u));  // the inner one has it on its root
    }
    CHECK(!FindBayHull(0x001A1D8Eu) && !FindBayHull(0u));  // a walk-in bay

    // The lid of an open floor hatch takes the player's group and the layer of a collision box, whatever else they have
    CHECK(FilterStoppingOthers(0x002A001Eu) == 0x002A0023u);
    CHECK(FilterStoppingOthers(0x0015C01Eu) == 0x00150023u);
    // Without a group it would stop the player too, or no one
    CHECK(!FilterStoppingOthers(0x0000001Eu) && !FilterStoppingOthers(0xFFFFFFFFu));

    // Each of the game's bays has a model for its shaft, which is among the files that ship
    for (const float meters : { 3.50f, 3.55f, 4.05f }) {
        const auto* const path = FindShaftModel(meters);
        CHECK(path && std::filesystem::is_regular_file(std::filesystem::path{ "assets" } / path));
    }
    CHECK(FindShaftModel(3.50f) != FindShaftModel(3.55f));
    CHECK(FindShaftModel(4.0485f) == FindShaftModel(4.05f));
    CHECK(!FindShaftModel(3.80f));
}
