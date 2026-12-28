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

    // Only the two ends of a landing bay relabel Activate and offer the Jump shortcut while closed.
    constexpr ShipTransitionConfig kDefault{};
    constexpr ShipTransitionConfig kAutoClimb{ .ladderHatchAutoClimb = true };
    const auto                     sameLabel = [](const char* a, const char* b) {
        return (!a && !b) || (a && b && std::string_view{ a } == b);
    };
    const auto evaluate = [](std::uint32_t base, bool isEnabled, const ShipTransitionConfig& cfg, HatchOpenState state, bool isInAirlock = false) {
        return EvaluateHatchPrompt(base, isEnabled, cfg, state, isInAirlock);
    };
    for (const auto hatch : { kFormIdOutsideHatch, kFormIdInsideHatch }) {
        CHECK(HasHatchClimb(hatch, true, kDefault));
        CHECK(HasHatchClimb(hatch, true, { .dockedEnabled = false }));
        CHECK(!HasHatchClimb(hatch, false, kDefault));
        CHECK(!HasHatchClimb(hatch, true, { .ladderHatchClimb = false }));
        CHECK(!HasHatchClimb(hatch, true, { .landedEnabled = false }));

        // Closed: "Open" when auto-climb is off, game's own label when on; Jump through follows its setting.
        const auto closed = evaluate(hatch, true, kDefault, HatchOpenState::kClosed);
        CHECK(sameLabel(closed.activateLabel, "Open") && closed.showJumpPrompt);
        const auto closedNoJump = evaluate(hatch, true, { .ladderHatchJumpPrompt = false }, HatchOpenState::kClosed);
        CHECK(sameLabel(closedNoJump.activateLabel, "Open") && !closedNoJump.showJumpPrompt);
        const auto closedAuto = evaluate(hatch, true, kAutoClimb, HatchOpenState::kClosed);
        CHECK(sameLabel(closedAuto.activateLabel, nullptr) && closedAuto.showJumpPrompt);

        // Opening or open: "Climb" in both modes, and Jump stays free for jumping/boosting through the hatch.
        for (const auto openState : { HatchOpenState::kOpening, HatchOpenState::kOpen }) {
            for (const auto& cfg : { kDefault, kAutoClimb }) {
                const auto prompt = evaluate(hatch, true, cfg, openState);
                CHECK(sameLabel(prompt.activateLabel, "Climb") && !prompt.showJumpPrompt && !prompt.showLowerRamp);
            }
        }

        // As E climbs, an open hatch has its own button to let the ramp down again. No other one takes the key to the cockpit.
        for (const auto& cfg : { kDefault, kAutoClimb }) {
            const auto prompt = evaluate(hatch, true, cfg, HatchOpenState::kOpen, true);
            CHECK(sameLabel(prompt.activateLabel, "Climb") && !prompt.showJumpPrompt && prompt.showLowerRamp);
            for (const auto state : { HatchOpenState::kClosed, HatchOpenState::kOpening, HatchOpenState::kShutting }) {
                CHECK(evaluate(hatch, true, cfg, state, true) == evaluate(hatch, true, cfg, state));
            }
        }

        // Shutting: matches what pressing E will do, without hijacking Jump.
        const auto shutting = evaluate(hatch, true, kDefault, HatchOpenState::kShutting);
        CHECK(sameLabel(shutting.activateLabel, "Open") && !shutting.showJumpPrompt);
        const auto shuttingAuto = evaluate(hatch, true, kAutoClimb, HatchOpenState::kShutting);
        CHECK(sameLabel(shuttingAuto.activateLabel, nullptr) && !shuttingAuto.showJumpPrompt);

        // Disabled mod, landed transitions, or ladder hatches leave the prompt alone.
        for (const auto state : { HatchOpenState::kClosed, HatchOpenState::kOpen }) {
            const auto off = evaluate(hatch, false, kDefault, state);
            CHECK(!off.activateLabel && !off.showJumpPrompt);
            const auto noClimb = evaluate(hatch, true, { .ladderHatchClimb = false }, state);
            CHECK(!noClimb.activateLabel && !noClimb.showJumpPrompt);
            const auto noLanded = evaluate(hatch, true, { .landedEnabled = false }, state);
            CHECK(!noLanded.activateLabel && !noLanded.showJumpPrompt);
        }
    }
    for (const auto door : { kFormIdDockingHatchCeiling, kFormIdDockingHatchFloor, 0x00169FABu, 0u }) {
        CHECK(!HasHatchClimb(door, true, kDefault));
        CHECK(!HasHatchClimb(door, true, { .landedEnabled = false }));
        for (const auto state : { HatchOpenState::kClosed, HatchOpenState::kOpen }) {
            const auto prompt = evaluate(door, true, kDefault, state);
            CHECK(!prompt.activateLabel && !prompt.showJumpPrompt);
        }
    }

    // An open walk-in door offers to shut it, and nothing where the key does nothing.
    const auto shut = EvaluateOpenBayPrompt(BayDoorPress::kClose);
    CHECK(sameLabel(shut.activateLabel, "Close") && !shut.hideActivate && !shut.showJumpPrompt && !shut.showLowerRamp);
    CHECK(EvaluateOpenBayPrompt(BayDoorPress::kKeepOpen) == HatchPromptState{ .hideActivate = true });
    CHECK(EvaluateOpenBayPrompt(BayDoorPress::kOtherDoor) == HatchPromptState{});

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
        const auto model = FindShaftModel(meters);
        CHECK(model && model->meters == meters && std::filesystem::is_regular_file(std::filesystem::path{ "assets" } / model->path));
        CHECK(model && (model->lidRiseMeters > 0.0f) == (meters == 4.05f));  // only the Hope 4 has its ceiling above the lid
    }
    CHECK(FindShaftModel(4.0485f)->meters == 4.05f);
    CHECK(!FindShaftModel(3.80f));
}
