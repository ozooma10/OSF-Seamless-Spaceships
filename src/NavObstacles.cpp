#include "NavObstacles.h"

#include "EngineBindings.h"

#include <cstddef>
#include <cstdint>

namespace OSF::Seamless::NavObstacles
{
    namespace
    {
        // CommonLibSF has none of these. Only what is read here is named.
        struct Note
        {
            Note*         next;
            Note*         previous;
            std::uint64_t value;
        };

        // A ring that starts and ends with a note of its own, or nothing at all.
        struct Notes
        {
            Note* ring{ nullptr };
        };

        struct Obstacle
        {
            std::byte     unk00[0x98];
            Notes         notes;     // 98
            std::uint64_t unkA0;     // A0
            std::uint32_t refId;     // A8
            std::uint32_t unkAC;     // AC
        };
        static_assert(offsetof(Obstacle, notes) == 0x98 && offsetof(Obstacle, refId) == 0xA8 && sizeof(Obstacle) == 0xB0);

        // The obstacles in one part of the world.
        struct Area
        {
            std::byte     unk00[0x58];
            std::uint32_t count;     // 58
            std::uint32_t capacity;  // 5C
            Obstacle*     obstacles; // 60
        };
        static_assert(offsetof(Area, count) == 0x58 && offsetof(Area, obstacles) == 0x60);

        [[nodiscard]] const Obstacle* FindObstacle(const Area& area, std::uint32_t refId)
        {
            for (std::uint32_t i = 0; i < area.count; ++i) {
                if (area.obstacles[i].refId == refId) {
                    return &area.obstacles[i];
                }
            }
            return nullptr;
        }

        [[nodiscard]] bool IsCopy(const Notes& left, const Notes& right)
        {
            if (!left.ring || !right.ring) {
                return false;
            }
            const auto* a = left.ring->next;
            const auto* b = right.ring->next;
            for (; a != left.ring && b != right.ring; a = a->next, b = b->next) {
                if (a->value != b->value) {
                    return false;
                }
            }
            return a == left.ring && b == right.ring;
        }

        // Runs in one of the game's background jobs, which holds the lock on all of this. The game has just copied the notes from
        // where the obstacle was, for the case that it is somewhere else now. If it is still there, this call keeps them anyway.
        struct AddObstacle
        {
            static void Modified(Area* area, const Obstacle* update, const Notes* earlier)
            {
                const Notes       none;
                const auto* const known = FindObstacle(*area, update->refId);
                Original(area, update, known && IsCopy(known->notes, *earlier) ? &none : earlier);
            }

            static inline REL::THook Original{ REL::ID(Engine::IDs::NavObstacles_Update), Engine::Offsets::kNavObstaclesAddCall, Modified };
        };
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<AddObstacle>();
    }
}
