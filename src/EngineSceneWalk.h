#pragma once

#include <cstdint>

namespace OSF::Seamless::Engine
{
    inline constexpr int kMaxSceneWalkDepth = 10;

    // Visits a model's nodes and pieces, each before what hangs below it, with how deep it is.
    template <class Fn>
    void WalkSceneGraphBounded(RE::NiAVObject* root, Fn&& visit)
    {
        constexpr std::uint32_t kMaxVisited = 512u;
        constexpr std::uint16_t kMaxNodeChildren = 512u;

        std::uint32_t visited = 0u;
        auto          walk = [&](auto&& self, RE::NiAVObject* obj, int depth) -> void {
            if (!obj || depth > kMaxSceneWalkDepth || visited >= kMaxVisited) {
                return;
            }
            ++visited;
            visit(*obj, depth);

            const auto* const node = obj->GetAsNiNode();
            if (!node || !node->children || node->childrenSize > kMaxNodeChildren) {
                return;
            }
            for (std::uint16_t i = 0u; i < node->childrenSize && visited < kMaxVisited; ++i) {
                if (auto* child = node->children[i]; child) {
                    self(self, child, depth + 1);
                }
            }
        };
        walk(walk, root, 0);
    }

    // Shows a model or a piece of one where its local transform puts it, without waiting for the game's next update of it.
    inline void UpdateNow(RE::NiAVObject& model)
    {
        RE::NiUpdateData data{};
        data.flags = data.flags2 = data.flags3 = 0u;
        model.Update(&data);
    }
}
