#pragma once

#include "DoorwayMath.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// The airlock between a docked ship and a starstation, as far as that needs no game: what it is made of, where it goes, whether
// there is room for it, and when it may come and go. DockedAirlock does the rest.
//
// It is three rooms that look the same. The mod puts one behind the docking door of each vessel, and the third is the chamber
// between them, which the game moves the player through. tools/authoring/build_airlock_plugin.py makes all three.
namespace OSF::Seamless
{
    enum class AirlockSide : std::uint8_t
    {
        kShip = 0,  // the player's own
        kStation
    };

    [[nodiscard]] constexpr AirlockSide OtherSide(AirlockSide side) noexcept
    {
        return side == AirlockSide::kShip ? AirlockSide::kStation : AirlockSide::kShip;
    }

    // A piece of the room at a docking door. All positions are relative to that room's outer door, with the deck at 0. The yaw
    // and the way from the docking door differ between the sides, so each side has its own list.
    struct AirlockPart
    {
        std::uint32_t localFormId;
        Vec3          pos;
        float         yaw;
    };

    // tools/audit-hygiene.py compares the numbers below with the plugin.
    namespace AirlockPlugin
    {
        inline constexpr std::string_view kFileName = "OSF Seamless Spaceships.esm";

        inline constexpr std::array<std::uint32_t, 2> kHoldingCells{ 0x800u, 0x801u };  // where the parts wait, by side
        inline constexpr std::uint32_t                kChamber = 0x802u;
        inline constexpr std::array<std::uint32_t, 2> kOuterDoors{ 0x810u, 0x811u };
        inline constexpr std::array<std::uint32_t, 2> kInnerDoors{ 0x812u, 0x813u };  // the chamber's, to that side

        inline constexpr float kQuarterTurn = std::numbers::pi_v<float> / 2.0f;

        // The outer door comes last, because it is the one that the player can use.
        inline constexpr auto kShipParts = std::to_array<AirlockPart>({
            { 0x830u, { 0.0f, 2.0f, 0.0f }, 0.0f },             // liner
            { 0x831u, { -0.85f, 0.0f, -0.80f }, -kQuarterTurn },  // walls behind it
            { 0x832u, { 0.85f, 4.0f, -0.80f }, kQuarterTurn },
            { 0x833u, { 0.0f, 0.76f, 2.0f }, 0.0f },  // lights
            { 0x834u, { 0.0f, 2.0f, 2.0f }, 0.0f },
            { 0x835u, { 0.0f, 3.24f, 2.0f }, 0.0f },
            { 0x836u, { 0.0f, 2.0f, 1.40f }, 0.0f },              // exposure and colors
            { 0x837u, { 0.0f, 4.0f, -0.06f }, -kQuarterTurn },  // what looks like the chamber's other door
            { 0x810u, { 0.0f, 0.0f, -0.06f }, kQuarterTurn },
        });
        inline constexpr auto kStationParts = std::to_array<AirlockPart>({
            { 0x870u, { 0.0f, -2.0f, 0.0f }, 0.0f },
            { 0x871u, { -0.85f, -4.0f, -0.80f }, -kQuarterTurn },
            { 0x872u, { 0.85f, 0.0f, -0.80f }, kQuarterTurn },
            { 0x873u, { 0.0f, -3.24f, 2.0f }, 0.0f },
            { 0x874u, { 0.0f, -2.0f, 2.0f }, 0.0f },
            { 0x875u, { 0.0f, -0.76f, 2.0f }, 0.0f },
            { 0x876u, { 0.0f, -2.0f, 1.40f }, 0.0f },
            { 0x877u, { 0.0f, -4.0f, -0.06f }, kQuarterTurn },
            { 0x811u, { 0.0f, 0.0f, -0.06f }, -kQuarterTurn },
        });

        [[nodiscard]] constexpr std::span<const AirlockPart> PartsOf(AirlockSide side) noexcept
        {
            return side == AirlockSide::kShip ? std::span<const AirlockPart>{ kShipParts } : std::span<const AirlockPart>{ kStationParts };
        }
    }

    inline constexpr float kAirlockLengthMeters = 4.0f;

    // How far into the vessel the room's outer door stands. What is left behind the room's far end is as thick as the docking
    // door's own leaf.
    struct DockingDoorSpec
    {
        std::uint32_t baseFormId;
        float         metersToOuterDoor;
    };

    // The hatches in the ceiling and the floor are not among them: this airlock is level.
    inline constexpr auto kDockingDoors = std::to_array<DockingDoorSpec>({
        { 0x00169FABu, 4.60f },  // ShpGenIntPerSmWallMid_ExLg_DockingDoor01_Load
        { 0x0005E82Fu, 4.75f },  // ShpGenIntPerSmWallMid_ExSm_DockingDoor01_Load
    });

    [[nodiscard]] constexpr const DockingDoorSpec* FindDockingDoor(std::uint32_t baseFormId) noexcept
    {
        const auto found = std::ranges::find(kDockingDoors, baseFormId, &DockingDoorSpec::baseFormId);
        return found != kDockingDoors.end() ? &*found : nullptr;
    }

    inline constexpr std::uint32_t kDoubleHatch = 0x000116CBu;  // ShipHatchDbl_01

    // Ladders and hatches that an airlock must not stand on. Rays miss them, because they are open or have no collision there.
    [[nodiscard]] constexpr bool IsLadderOrHatch(std::uint32_t baseFormId) noexcept
    {
        constexpr auto kBases = std::to_array<std::uint32_t>({
            0x002CC223u,  // ShipLadder2x
            0x001033B2u,  // ShipLadder3x
            0x001033B1u,  // ShipLadder4x
            0x00144F85u,  // ShipFloorLoadHatch
            kDoubleHatch,
        });
        return std::ranges::contains(kBases, baseFormId);
    }

    // A docking door from inside its vessel, with points given as metres into the vessel, sideways and up from the door.
    struct DockingDoorPlace
    {
        Vec3  pos{};
        float yaw{ 0.0f };
        float metersToOuterDoor{ 0.0f };

        [[nodiscard]] Vec3 At(float into, float sideways, float up) const noexcept;
        [[nodiscard]] Vec3 Measure(const Vec3& point) const noexcept;  // the reverse, as x, y and z
    };

    // Where the room stands.
    struct AirlockFrame
    {
        Vec3        outerDoor{};  // on the deck
        float       yaw{ 0.0f };
        AirlockSide side{ AirlockSide::kShip };

        [[nodiscard]] Vec3  ToWorld(const Vec3& local) const noexcept;
        [[nodiscard]] Vec3  ToLocal(const Vec3& world) const noexcept;
        // Inside the room, or so close to its outer door that the leaf would touch them.
        [[nodiscard]] bool  Holds(const Vec3& world, float marginMeters = 0.0f) const noexcept;
    };
    [[nodiscard]] AirlockFrame PlaceAirlock(AirlockSide side, const DockingDoorPlace& door, float deckZ) noexcept;

    // Whether there is room
    struct Ray
    {
        Vec3 from{};
        Vec3 to{};
    };

    struct RayHit
    {
        Vec3         point{};
        Vec3         normal{};
        std::uint8_t layer{ 0 };  // of the game's collision layers
    };
    using RayResult = std::optional<RayHit>;

    enum class BerthProblem : std::uint8_t
    {
        kNoFloor = 0,  // or not yet
        kUnevenFloor,
        kFloorTooFar,  // above or below the docking door
        kBump,
        kHole,
        kBlocked,
        kPassageway,
    };
    [[nodiscard]] std::string_view ToString(BerthProblem problem) noexcept;

    // The deck around the outer door, which has to meet the chamber's to the millimetre: the game keeps the player's height above
    // it on the way from one room to the next.
    [[nodiscard]] std::vector<Ray>                     AimAtDeck(const DockingDoorPlace& door);
    [[nodiscard]] std::expected<float, BerthProblem>   ReadDeck(std::span<const RayResult> hits, float doorZ) noexcept;
    // The floor of the whole room, which is the vessel's own, and what a body would bump into.
    [[nodiscard]] std::vector<Ray>                     AimAtFloor(const DockingDoorPlace& door, float deckZ);
    [[nodiscard]] std::optional<BerthProblem>          ReadFloor(std::span<const RayResult> hits, float deckZ) noexcept;
    [[nodiscard]] std::vector<Ray>                     AimAlongRoom(const DockingDoorPlace& door, float deckZ);

    // A door, ladder or hatch of the vessel, with the bounds of its model.
    struct Passageway
    {
        std::uint32_t baseFormId{ 0 };
        Vec3          pos{};
        Vec3          boundMin{};
        Vec3          boundMax{};
    };
    // Whether the room would stand on it or right in front of it.
    [[nodiscard]] bool IsCutOff(const DockingDoorPlace& door, const Passageway& passageway) noexcept;

    // The collision of a vessel that has just loaded can come in pieces, so a result only counts once it has stayed the same.
    class BerthSurvey
    {
    public:
        using Result = std::expected<float, BerthProblem>;

        // Returns the result once it is final.
        [[nodiscard]] std::optional<Result> Add(const Result& result) noexcept;

    private:
        std::optional<Result> m_last;
        int                   m_same{ 0 };
    };

    // What to do with the two rooms
    enum class AirlockStep : std::uint8_t
    {
        kNone = 0,
        kMount,
        kStow
    };

    enum class PlayerPlace : std::uint8_t
    {
        kElsewhere = 0,
        kVessel,  // one of the two that are docked
        kChamber
    };

    struct AirlockFacts
    {
        bool        isWanted{ false };    // switched on, and docked where there is room on both sides and the way is not barred
        bool        isStowed{ false };    // every part waits in its holding cell
        bool        isInPlace{ false };   // every part is where it goes now
        bool        isCrossing{ false };  // the game has been asked to move the player, or is at it
        bool        isSaving{ false };    // or about to. Only the save itself puts the rooms away.
        bool        isBusy{ false };      // a menu, a loading screen or the like
        bool        isOccupied{ false };  // somebody stands where a room goes, or would see it appear
        PlayerPlace player{ PlayerPlace::kElsewhere };
    };

    [[nodiscard]] constexpr AirlockStep NextAirlockStep(const AirlockFacts& facts) noexcept
    {
        // The chamber's doors lead to wherever the rooms are, and nothing else leads out of it.
        if (facts.player == PlayerPlace::kChamber || facts.isCrossing || facts.isSaving) {
            return AirlockStep::kNone;
        }
        if (!facts.isStowed) {
            return facts.isWanted && facts.isInPlace ? AirlockStep::kNone : AirlockStep::kStow;
        }
        const bool canAppear = facts.player == PlayerPlace::kVessel && !facts.isBusy && !facts.isOccupied;
        return facts.isWanted && canAppear ? AirlockStep::kMount : AirlockStep::kNone;
    }

    // The player sees a room appear when they are close to its place and any of it is in view. viewDir has the length 1, or 0
    // without a camera.
    [[nodiscard]] bool IsLookingAtRoom(const AirlockFrame& frame, const Vec3& viewPos, const Vec3& viewDir) noexcept;

    // What becomes of a press on one of the airlock's doors.
    enum class AirlockDoorAnswer : std::uint8_t
    {
        kUse = 0,
        kWait,  // until what is behind it has loaded
        kRefuse
    };

    struct AirlockDoorFacts
    {
        bool        isPlayer{ false };
        bool        isInner{ false };    // one of the chamber's two
        bool        isOpen{ false };     // or opening
        bool        isInRoom{ false };   // the player, who goes along as an outer door shuts
        bool        isMoving{ false };   // the player is being moved already
        bool        isDocked{ false };   // still, and the docking doors are not barred
        bool        isReady{ false };    // the vessel it leads to has loaded, and the game can take the player there
        AirlockSide leadsTo{ AirlockSide::kShip };
        AirlockSide cameFrom{ AirlockSide::kShip };  // for an inner door
    };

    [[nodiscard]] constexpr AirlockDoorAnswer AnswerAirlockDoor(const AirlockDoorFacts& facts) noexcept
    {
        using enum AirlockDoorAnswer;
        if (!facts.isPlayer || facts.isMoving) {
            return kRefuse;
        }
        if (!facts.isInner) {
            // It can always be shut. It only takes the player along when everything is ready.
            if (facts.isReady || (facts.isOpen && (!facts.isInRoom || !facts.isDocked))) {
                return kUse;
            }
            return facts.isDocked ? kWait : kRefuse;
        }
        // Once the station has gone, the ship is the only way out, wherever the player came from. Until then nobody turns back:
        // the game has unloaded the vessel they have left.
        if (!facts.isDocked ? facts.leadsTo == AirlockSide::kStation : facts.leadsTo == facts.cameFrom) {
            return kRefuse;
        }
        return facts.isReady ? kUse : kWait;
    }

    // A press on a door that waits for the vessel behind it
    struct AirlockDoorWait
    {
        bool   isInner{ false };
        bool   isUnloaded{ false };    // that vessel, and it is not loading either
        double msSincePress{ 0.0 };
        double msSinceLoading{ 0.0 };  // it was last seen loading, or the press if it was not
    };

    // Very large vessels can take several seconds to load. But none is loaded ahead in a fight, in a conversation or while memory
    // is short, and then the docking door behind the room is the way. It can take a moment to start, as right after the player has
    // left that vessel. From the chamber there is no other way, so there it gets longer.
    [[nodiscard]] constexpr bool HasWaitedEnough(const AirlockDoorWait& wait) noexcept
    {
        constexpr double kLongestMs = 15'000.0;
        constexpr double kIdleMs = 4000.0;
        constexpr double kNotLoadingMs = 1500.0;
        return wait.msSincePress >= kLongestMs || wait.msSinceLoading >= (wait.isUnloaded && !wait.isInner ? kNotLoadingMs : kIdleMs);
    }
}
