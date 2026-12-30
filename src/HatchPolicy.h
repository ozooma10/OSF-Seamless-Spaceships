#pragma once

#include "ShipPolicy.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// What is in the way of the ladder hatches of a landing bay, by the names in the game's models. The game keeps one copy of a
// name whatever its case, so compare them without case. Engine-free.
namespace OSF::Seamless
{
    struct HatchParts
    {
        std::string_view                lid{};
        std::string_view                latch{};
        std::string_view                collision{};  // of lid and ladder. Without a name it is that of the model's root
        std::array<std::string_view, 2> plates{};     // black ones that fill the hole behind the lid
    };

    inline constexpr HatchParts kOutsideHatchParts{
        .lid = "Hatch01_Point",
        .latch = "Lock01_Point",
        .collision = "collisionHelper_c_ShipCeilingLoadHatch001",
        .plates = { "ShipLadderMesh:59" }
    };
    // LadderMesh:0 is also part of the ladder. Engine::AddHatchParts has that part.
    inline constexpr HatchParts kInsideHatchParts{
        .lid = "Hatch",
        .latch = "Point001",
        .plates = { "LadderMesh:41", "LadderMesh:0" }
    };

    [[nodiscard]] constexpr const HatchParts& GetHatchParts(bool isInside) noexcept
    {
        return isInside ? kInsideHatchParts : kOutsideHatchParts;
    }

    [[nodiscard]] constexpr bool HasHatchClimb(
        std::uint32_t baseFormId, bool isPluginEnabled, const ShipTransitionConfig& cfg) noexcept
    {
        return isPluginEnabled && cfg.landedEnabled && cfg.ladderHatchClimb && IsLandingHatch(baseFormId);
    }

    enum class HatchOpenState : std::uint8_t
    {
        kClosed = 0,
        kOpening,
        kOpen,
        kShutting
    };

    // What a button says. HatchPrompt.cpp has the words.
    enum class PromptText : std::uint8_t
    {
        kGameDefault = 0,  // leaves the game's own text, such as Board or Exit
        kOpen,
        kClose,
        kClimb,  // up or down
        kJumpThrough,
        kLowerRamp,
        kRaisingRamp  // while it moves, not a command
    };

    struct HatchPromptState
    {
        PromptText activateLabel{ PromptText::kGameDefault };
        bool       hideActivate{ false };
        bool       showJumpPrompt{ false };
        bool       showLowerRamp{ false };

        [[nodiscard]] bool operator==(const HatchPromptState&) const = default;
    };

    // What an eligible, unbarred landing hatch shows outside combat. isInAirlock: the ramp stays up for as long as it is open.
    [[nodiscard]] constexpr HatchPromptState EvaluateHatchPrompt(
        std::uint32_t baseFormId, bool isPluginEnabled, const ShipTransitionConfig& cfg, HatchOpenState state, bool isInAirlock) noexcept
    {
        if (!HasHatchClimb(baseFormId, isPluginEnabled, cfg)) {
            return {};
        }
        const auto closedLabel = cfg.ladderHatchAutoClimb ? PromptText::kGameDefault : PromptText::kOpen;
        switch (state) {
        case HatchOpenState::kClosed:
            return {
                .activateLabel = closedLabel,
                .showJumpPrompt = cfg.ladderHatchJumpPrompt
            };
        case HatchOpenState::kOpening:
            return { .activateLabel = PromptText::kClimb };
        case HatchOpenState::kOpen:
            return { .activateLabel = PromptText::kClimb, .showLowerRamp = isInAirlock };
        case HatchOpenState::kShutting:
            return {
                .activateLabel = closedLabel,
                .showJumpPrompt = false
            };
        }
        return {};
    }

    // What a walk-in bay door shows while it stands open. The way through needs no key then.
    [[nodiscard]] constexpr HatchPromptState EvaluateOpenBayPrompt(BayDoorPress press) noexcept
    {
        switch (press) {
        case BayDoorPress::kClose:
            return { .activateLabel = PromptText::kClose };
        case BayDoorPress::kKeepOpen:
            return { .hideActivate = true };
        case BayDoorPress::kOtherDoor:
            break;
        }
        return {};
    }

    // The plugs below a ship's rooms (SMOD_Plug_*_Bottom). The game leaves the one above the bay's opening in place.
    [[nodiscard]] constexpr bool IsRoomBottomPlug(std::uint32_t baseFormId) noexcept
    {
        switch (baseFormId) {
        case 0x0004FBC0u:  // SMOD_Plug_Nova_Bottom
        case 0x00231E9Du:  // SMOD_Plug_Deimos_Bottom
        case 0x00231E18u:  // SMOD_Plug_Hope_Bottom
        case 0x00237E5Cu:  // SMOD_Plug_Stroud_Bottom
        case 0x00223F5Bu:  // SMOD_Plug_Taiyo_Bottom
        case 0x0002C701u:  // SMOD_Plug_Nova_Bottom_NoRemove
        case 0x0002C731u:  // SMOD_Plug_Hope_Cockpit_Bottom
        case 0x0002C733u:  // SMOD_Plug_Stroud_Cockpit_Bottom
        case 0x0018A8A7u:  // SMOD_Plug_Taiyo_Bottom_NoRemove
        case 0x00231AC7u:  // SMOD_Plug_Stroud_Bottom_NoRemove
        case 0x0031608Fu:  // SMOD_Plug_Deimos_Bottom_NoRemove
        case 0x0014ACB9u:  // LMOD_Plug_Nova_Bottom
        case 0x001DE454u:  // LMOD_Plug_Hope_Bottom
        case 0x002A084Du:  // LMOD_Plug_Deimos_Bottom
            return true;
        default:
            return false;
        }
    }

    // Rooms whose outer hull has a lip in the hatch hole, in the very planes of the liner that the floor inside has there. The
    // game never shows a room from outside and inside at once, but through an open hatch both are seen, and the two flicker.
    [[nodiscard]] constexpr bool IsRoomHullWithHatchLip(std::uint32_t baseFormId) noexcept
    {
        switch (baseFormId) {
        case 0x000D40AAu:  // SMOD_Hab_Nova_1L1W1H
        case 0x00030210u:  // SMOD_Hab_Nova_2L1W1H
        case 0x000D40A9u:  // SMOD_Hab_Nova_2L2W1H
        case 0x000D40A6u:  // SMOD_Hab_Nova_2L3W1H
        case 0x00036675u:  // SMOD_Hab_Nova_3L1W1H
        case 0x000D40A8u:  // SMOD_Hab_Nova_3L2W1H
        case 0x000D40A7u:  // SMOD_Hab_Nova_3L3W1H
        case 0x0017AD09u:  // SMOD_Cockpit_Nova_Magellan-C1
        case 0x0003020Au:  // SMOD_Docker_Nova_DB1_TOP
        case 0x0009071Fu:  // SMOD_Hab_Hope_1L1W1H
        case 0x00059B25u:  // SMOD_Hab_Hope_2L1W1H
        case 0x00236277u:  // SMOD_Hab_Hope_2L2W1H_A
        case 0x0023627Au:  // SMOD_Hab_Hope_2L3W1H_A
        case 0x00236273u:  // SMOD_Hab_Hope_3L1W1H
        case 0x00236275u:  // SMOD_Hab_Hope_3L2W1H
        case 0x00236279u:  // SMOD_Hab_Hope_3L3W1H_A
        case 0x00236268u:  // SMOD_Hab_Hope_Fuselage_B
        case 0x00236252u:  // SMOD_Hab_Hope_Fuselage_C
        case 0x00236266u:  // SMOD_Hab_Hope_Fuselage_D
        case 0x00236248u:  // SMOD_Cockpit_Hope_Overseer-300
        case 0x00059B24u:  // SMOD_Hab_Black_Bonny-3_NEW
            return true;
        default:
            return false;
        }
    }

    // How far such a hull goes aside, along the hatch's own axes. Its lip then ends behind the liner at the ladder and behind
    // the cushions on the other sides. In both directions, as two lips face each way. 2 mm are too few for the Nova rooms.
    inline constexpr float kRoomHullTowardsLadderMeters = 0.006f;
    inline constexpr float kRoomHullSidewaysMeters = 0.003f;

    // The hull of a bay has no hole in its roof. Its collision is one body with the walls and the ramp, and the inner hull of
    // the Hope 4 is one with the floor as well, so it may only be gone while the player passes the roof.
    struct BayHull
    {
        std::uint32_t                     baseFormId{ 0u };
        std::string_view                  collision{};  // without a name it is that of the model's root
        std::span<const std::string_view> roof{};       // what can be seen across the opening
    };

    // Two plates and the decals on them. With its plate gone, a decal shows on whatever is behind it, even the floor below.
    inline constexpr std::array<std::string_view, 7> kHope4Roof{ "Main:129", "Object7194:119", "DecalTrims:0", "DecalTrims:3",
        "DecalTrims:5", "DecalTrims:7", "Bolts:7" };

    [[nodiscard]] constexpr std::optional<BayHull> FindBayHull(std::uint32_t baseFormId) noexcept
    {
        constexpr std::array kHulls{
            BayHull{ .baseFormId = 0x00030211u,  // SMOD_Bay_Nova_NG-6
                .collision = "Base" },
            BayHull{ .baseFormId = 0x0023BBD6u,  // SMOD_Bay_Deimos_120LD_Fore
                .collision = "collisionHelper_c_SMOD_Bay_Deimos_120LD_Fore001" },
            BayHull{ .baseFormId = 0x00239315u,  // SMOD_Bay_Deimos_120LD_Aft
                .collision = "collisionHelper_c_SMOD_Bay_Deimos_120LD_Aft001" },
            BayHull{ .baseFormId = 0x00059B2Cu,  // SMOD_Bay_Hope_Hope-4
                .collision = "collisionHelper_C_SMOD_Bay_Hope_Hope-4_Fore001", .roof = kHope4Roof },
            BayHull{ .baseFormId = 0x0005C760u }  // SMOD_LandBay_Hope_Interior
        };
        for (const auto& hull : kHulls) {
            if (hull.baseFormId == baseFormId) {
                return hull;
            }
        }
        return std::nullopt;
    }

    // The model that closes the shaft between two hatches which are this far apart. The hatches themselves only cover the
    // lowest 2.93 m and the highest 0.50 m.
    struct ShaftModel
    {
        float       meters{ 0.0f };
        const char* path{ nullptr };
        float       lidRiseMeters{ 0.0f };  // of the lid outside, up to the slot that the model has for it
    };

    // There is one for each height of the game's own bays, and nothing for any other.
    [[nodiscard]] constexpr std::optional<ShaftModel> FindShaftModel(float shaftMeters) noexcept
    {
        constexpr std::array kModels{
            ShaftModel{ .meters = 3.50f, .path = "meshes/osfseamlessspaceships/hatchshaft350.nif" },  // Nova NG-6
            ShaftModel{ .meters = 3.55f, .path = "meshes/osfseamlessspaceships/hatchshaft355.nif" },  // both Deimos 120LD
            // Hope 4. Its ceiling is 22 cm above the lid, which would slide into the open there.
            ShaftModel{ .meters = 4.05f, .path = "meshes/osfseamlessspaceships/hatchshaft405.nif", .lidRiseMeters = 0.267f }
        };
        constexpr float kToleranceMeters = 0.02f;
        for (const auto& model : kModels) {
            if (shaftMeters > model.meters - kToleranceMeters && shaftMeters < model.meters + kToleranceMeters) {
                return model;
            }
        }
        return std::nullopt;
    }

    // What the lid of an open floor hatch collides with: everyone who walks, but not the player. In the game's collision filter
    // (IDs 125616 and 125618) two bodies of one group never meet, unless both are body parts. For others its layer decides, and
    // the game's table lets a collision box stop characters but no camera, crosshair, shot or loose object. Empty when the
    // player's own filter has no group.
    [[nodiscard]] constexpr std::optional<std::uint32_t> FilterStoppingOthers(std::uint32_t playerFilter) noexcept
    {
        constexpr std::uint32_t kGroupMask = 0xFFFF0000u;
        constexpr std::uint32_t kCollisionBoxLayer = 35u;
        const std::uint32_t     group = playerFilter & kGroupMask;
        if (group == 0u || group == kGroupMask) {
            return std::nullopt;
        }
        return group | kCollisionBoxLayer;
    }
}
