#include "EngineBindings.h"

// The models come from tools/authoring/build_hatch_parts.py.
namespace OSF::Seamless::Engine
{
    namespace
    {
        constexpr std::string_view kPartsName = "OSFHatchParts";
        constexpr std::string_view kLadderTopName = "OSFHatchLadderTop";
        constexpr float            kLadderTopRiseMeters = 0.5f;  // two rungs

        // Meshes are drawn only below a BSFadeNode, because it owns the renderer's model.
        [[nodiscard]] RE::NiPointer<RE::BSFadeNode> NewFadeNode()
        {
            using allocate_t = void* (*)(std::size_t);
            using construct_t = RE::BSFadeNode* (*)(void*);
            static REL::Relocation<allocate_t>  allocateFn{ REL::ID(IDs::EngineAllocate) };
            static REL::Relocation<construct_t> constructFn{ REL::ID(IDs::BSFadeNodeConstruct) };
            auto* const memory = allocateFn(sizeof(RE::BSFadeNode));
            return RE::NiPointer<RE::BSFadeNode>{ memory ? constructFn(memory) : nullptr };
        }

        // A copy of a model file's root. CommonLibSF has no binding for the game's model database.
        [[nodiscard]] RE::NiPointer<RE::NiAVObject> LoadModel(const char* path)
        {
            struct Params
            {
                std::uint32_t flags{ 0x12000001u };
                std::byte     unk04[12]{};
            };
            struct Entry
            {
                virtual ~Entry() = default;
                virtual void Release() = 0;

                std::byte       unk08[0x18];
                RE::NiAVObject* model;  // 20
            };
            static_assert(offsetof(Entry, model) == 0x20);
            using demand_t = std::int32_t (*)(const char*, Entry**, const Params&);
            using clone_t = RE::NiObject* (*)(RE::NiObject*);
            static REL::Relocation<demand_t> demandFn{ REL::ID(IDs::ModelDBDemand) };
            static REL::Relocation<clone_t>  cloneFn{ REL::ID(IDs::NiObjectClone) };

            Entry* entry = nullptr;
            if (demandFn(path, &entry, Params{}) != 0 || !entry) {
                return {};
            }
            RE::NiPointer<RE::NiAVObject> copy{ entry->model ? static_cast<RE::NiAVObject*>(cloneFn(entry->model)) : nullptr };
            entry->Release();
            return copy;
        }

        [[nodiscard]] RE::NiAVObject* FindChild(RE::NiAVObject* parent, std::string_view name)
        {
            const RE::BSFixedString wanted{ name };
            const auto* const       node = parent ? parent->GetAsNiNode() : nullptr;
            for (std::uint16_t i = 0u; node && node->children && i < node->childrenSize; ++i) {
                if (auto* const child = node->children[i]; child && child->name == wanted) {
                    return child;
                }
            }
            return nullptr;
        }

        void ShowWhereItIs(RE::NiAVObject& parts)
        {
            RE::NiUpdateData data{};
            data.flags = data.flags2 = data.flags3 = 0u;
            parts.Update(&data);
        }
    }

    bool AddHatchParts(RE::TESObjectREFR* insideHatch, float shaftMeters)
    {
        const auto  root = insideHatch ? insideHatch->Get3D(false) : nullptr;
        auto* const hatchNode = root ? root->GetAsNiNode() : nullptr;
        if (!hatchNode || FindChild(hatchNode, kPartsName)) {
            return hatchNode != nullptr;
        }
        const auto ladder = LoadModel("meshes/osfseamlessspaceships/hatchladder.nif");
        const auto top = LoadModel("meshes/osfseamlessspaceships/hatchladdertop.nif");
        const auto parts = NewFadeNode();
        if (!ladder || !top || !parts) {
            return false;
        }
        parts->name = kPartsName;
        parts->local.MakeIdentity();
        parts->AttachChild(ladder.get(), true);
        top->name = kLadderTopName;
        parts->AttachChild(top.get(), true);
        const auto* const shaftPath = FindShaftModel(shaftMeters);
        const auto        shaft = shaftPath ? LoadModel(shaftPath) : nullptr;
        if (shaft) {
            parts->AttachChild(shaft.get(), true);
        }
        hatchNode->AttachChild(parts.get(), true);
        ShowWhereItIs(*parts);
        return shaft || !shaftPath;
    }

    void RaiseLadderTop(RE::TESObjectREFR* insideHatch, float openShare)
    {
        const auto  root = insideHatch ? insideHatch->Get3D(false) : nullptr;
        auto* const parts = FindChild(root.get(), kPartsName);
        if (auto* const top = FindChild(parts, kLadderTopName)) {
            top->local.translate.z = kLadderTopRiseMeters * openShare;
            ShowWhereItIs(*parts);
        }
    }

    void RemoveHatchParts(RE::TESObjectREFR* insideHatch)
    {
        const auto root = insideHatch ? insideHatch->Get3D(false) : nullptr;
        if (auto* const parts = FindChild(root.get(), kPartsName)) {
            parts->parent->DetachChildNoOut(parts);
        }
    }
}
