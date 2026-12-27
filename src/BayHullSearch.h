#pragma once

#include "ShipPolicy.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace OSF::Seamless
{
    // Only the runtime IDs change at data load. Leave the specs in the static table.
    struct BayHullCatalog
    {
        constexpr BayHullCatalog()
        {
            // Vanilla shells also work before data load and in the standalone observer.
            for (std::size_t i = 0; i < kHorizontalBayHulls.size(); ++i) {
                if (kHorizontalBayHulls[i].plugin.empty()) {
                    baseFormIds[i] = kHorizontalBayHulls[i].localFormId;
                }
            }
        }

        [[nodiscard]] constexpr const HorizontalBayHullSpec* Find(std::uint32_t baseFormId) const noexcept
        {
            if (baseFormId == 0u) {
                return nullptr;
            }
            const auto it = std::ranges::find(baseFormIds, baseFormId);
            return it == baseFormIds.end() ? nullptr : &kHorizontalBayHulls[it - baseFormIds.begin()];
        }

        std::array<std::uint32_t, kHorizontalBayHulls.size()> baseFormIds{};
    };

    struct BayHullMatch
    {
        std::uint32_t         refFormId;
        HorizontalBayHullKind kind;
        float                 seamOffsetLocal;
        float                 distSq;
    };

    // The longest bay reaches 12 m from its origin and the upper door is at most 7 m above it.
    // Allow for lateral alignment error as well. Exact matching still uses the individual spec.
    inline constexpr float kBayHullSearchRadiusMeters = 15.0f;

    // As with ladder bays, a ship's parts live in the exterior door, ship or persistent cell.
    // The door and ship can straddle a cell boundary. Visit each distinct cell once, even on a miss.
    template <class Cell, class Scan>
    [[nodiscard]] std::optional<BayHullMatch> FindMatchingBayHull(
        const BayHullCatalog& hulls, const DoorEndpoint& door, Vec2 bayToCabin,
        Cell* doorCell, Cell* shipCell, Cell* persistentCell, Scan scan)
    {
        std::optional<BayHullMatch> best;
        const auto consider = [&](std::uint32_t refFormId, std::uint32_t baseFormId, Vec3 pos) {
            const auto* const spec = hulls.Find(baseFormId);
            if (!spec) {
                return;
            }
            const auto offset = ComputeBayHullSeamOffset(
                door, bayToCabin, pos, spec->halfExtentMeters, spec->minDoorDeltaZ, spec->maxDoorDeltaZ);
            if (!offset) {
                return;
            }
            const float dx = door.pos.x - pos.x;
            const float dy = door.pos.y - pos.y;
            const float dz = door.pos.z - pos.z;
            const float distSq = dx * dx + dy * dy + dz * dz;
            // A solid interior wall rules out a walk even if a shell was closer.
            const bool overridesShell = spec->kind == HorizontalBayHullKind::kUncutInteriorWall &&
                                        best && best->kind != spec->kind;
            if (!best || overridesShell || (spec->kind == best->kind && distSq < best->distSq)) {
                best = BayHullMatch{ refFormId, spec->kind, *offset, distSq };
            }
        };

        if (doorCell) {
            scan(*doorCell, door.pos, kBayHullSearchRadiusMeters, consider);
        }
        if (shipCell && shipCell != doorCell) {
            scan(*shipCell, door.pos, kBayHullSearchRadiusMeters, consider);
        }
        if (persistentCell && persistentCell != doorCell && persistentCell != shipCell) {
            scan(*persistentCell, door.pos, kBayHullSearchRadiusMeters, consider);
        }
        return best;
    }
}
