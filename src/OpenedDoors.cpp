#include "OpenedDoors.h"

#include "EngineBindings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace OSF::Seamless::OpenedDoors
{
    namespace
    {
        // Where each piece of a door is within it. The game draws a door from this alone.
        using Look = std::vector<RE::NiTransform>;

        struct Door
        {
            std::uint32_t           formId{ 0 };
            Look                    openLook{};        // empty while it is not known
            const RE::BGSModelNode* model{ nullptr };  // set while it is held in that look, and only to tell it from others
            int                     heldFrames{ 0 };
            int                     putBack{ 0 };      // how often the game wanted to draw something else
            int                     calmUpdates{ 0 };  // since then
            std::uint64_t           hiddenParts{ 0 };
            int                     hiddenFramesLeft{ 0 };
        };
        // Models are updated on several threads, and a world can be torn down on another one. Never call the game while
        // holding the lock, because opening a door can update its model right there.
        std::mutex        g_mutex;
        std::vector<Door> g_doors;
        std::atomic<int>  g_heldCount{ 0 };  // spares all other models the lock

        [[nodiscard]] RE::BGSModelNode* GetModel(RE::TESObjectREFR& door)
        {
            const auto  root = door.Get3D(false);
            auto* const fadeNode = root ? root->GetAsFadeNode() : nullptr;
            return fadeNode ? fadeNode->bgsModelNode.get() : nullptr;
        }

        [[nodiscard]] std::span<RE::NiTransform> GetPieces(const RE::BGSModelNode& model)
        {
            const auto* const local = model.rig ? model.rig->local : nullptr;
            return local && local->data ? std::span{ local->data, model.rigBoneCount } : std::span<RE::NiTransform>{};
        }

        [[nodiscard]] bool IsSamePlace(const RE::NiTransform& a, const RE::NiTransform& b)
        {
            constexpr float kTolerance = 0.005f;  // meters, and for the axes

            if (a.translate.GetDistance(b.translate) > kTolerance) {
                return false;
            }
            for (std::size_t row = 0; row < 3; ++row) {
                for (std::size_t column = 0; column < 3; ++column) {
                    if (std::fabs(a.rotate[row][column] - b.rotate[row][column]) > kTolerance) {
                        return false;
                    }
                }
            }
            return true;
        }

        void PutBack(const RE::BGSModelNode& model)
        {
            std::scoped_lock lock{ g_mutex };
            const auto       door = std::ranges::find(g_doors, &model, &Door::model);
            if (door == g_doors.end()) {
                return;
            }
            const auto pieces = GetPieces(model);
            if (pieces.size() != door->openLook.size()) {
                return;
            }
            if (std::ranges::equal(pieces, door->openLook, IsSamePlace)) {
                ++door->calmUpdates;
                return;
            }
            std::ranges::copy(door->openLook, pieces.begin());
            ++door->putBack;
            door->calmUpdates = 0;
        }

        // The last step before a model is drawn: it works out where its pieces are in the world.
        struct ModelUpdate
        {
            static bool Modified(RE::BGSModelNode* model, void* parent, RE::NiUpdateData* data, RE::NiTransform* moved)
            {
                if (g_heldCount.load(std::memory_order_relaxed) != 0) {
                    PutBack(*model);
                }
                return Original(model, parent, data, moved);
            }

            static inline REL::THookVFT Original{ RE::VTABLE::BGSModelNode[0], Engine::Offsets::kModelNodeUpdateVtableSlot, Modified };
        };

        [[nodiscard]] Door& GetDoorLocked(std::uint32_t formId)
        {
            const auto door = std::ranges::find(g_doors, formId, &Door::formId);
            return door != g_doors.end() ? *door : g_doors.emplace_back(Door{ .formId = formId });
        }

        void CountHeldLocked()
        {
            g_heldCount.store(static_cast<int>(std::ranges::count_if(g_doors, [](const Door& door) { return door.model != nullptr; })),
                std::memory_order_relaxed);
        }

        // Returns false when its open look is not known, or belongs to another model.
        [[nodiscard]] bool Hold(RE::TESObjectREFR& ref)
        {
            const auto* const model = GetModel(ref);
            const std::size_t pieceCount = model ? GetPieces(*model).size() : 0;

            std::scoped_lock lock{ g_mutex };
            auto&            door = GetDoorLocked(ref.GetFormID());
            door.model = pieceCount != 0 && pieceCount == door.openLook.size() ? model : nullptr;
            door.heldFrames = door.putBack = door.calmUpdates = 0;
            CountHeldLocked();
            return door.model != nullptr;
        }

        void Service(std::uint32_t formId)
        {
            constexpr int kCalmUpdates = 10;
            constexpr int kMostHeldFrames = 60;

            auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(formId);
            const bool  isThere = ref && !ref->IsDisabled() && !ref->IsDeleted() && ref->Get3D(false);

            Door          released{};
            std::uint64_t partsToShow = 0;
            {
                std::scoped_lock lock{ g_mutex };
                const auto       door = std::ranges::find(g_doors, formId, &Door::formId);
                if (door == g_doors.end()) {
                    return;
                }
                if (door->hiddenFramesLeft != 0 && (!isThere || --door->hiddenFramesLeft == 0)) {
                    door->hiddenFramesLeft = 0;
                    partsToShow = std::exchange(door->hiddenParts, 0);
                }
                if (door->model && (!isThere || door->calmUpdates >= kCalmUpdates || ++door->heldFrames == kMostHeldFrames)) {
                    released = *door;
                    door->model = nullptr;
                    CountHeldLocked();
                }
            }
            if (!isThere) {
                return;
            }
            if (partsToShow != 0) {
                (void)Engine::SetRefPartsHidden(ref, false, partsToShow);
            }
            if (released.model) {
                if (released.putBack != 0 && released.calmUpdates < kCalmUpdates) {
                    REX::WARN("[Ship] Bay door 0x{:08X} looks shut although the way through it is open", formId);
                } else {
                    REX::INFO("[Ship] Bay door 0x{:08X} kept its open look, put back {} times in {} frames",
                        formId, released.putBack, released.heldFrames);
                }
            }
        }
    }

    bool AreHooksInstalled()
    {
        return Engine::AreInstalled<ModelUpdate>();
    }

    bool Open(RE::TESObjectREFR& ref)
    {
        constexpr int kHiddenFrames = 2;

        const bool isHeld = Hold(ref);  // first, because opening it can already update the model
        (void)Engine::ClearDoorAnimInProgress(&ref);
        if (Engine::GetDoorOpenState(&ref) == DoorOpenState::kOpen) {
            (void)Engine::SetDoorOpenAnim(&ref, false, true);  // or its animation may take it for open and do nothing
        }
        if (!Engine::SetDoorOpenAnim(&ref, true, true)) {
            Remove(ref.GetFormID());
            return false;
        }
        if (!isHeld) {
            const auto       hiddenParts = Engine::SetRefPartsHidden(&ref, true);
            std::scoped_lock lock{ g_mutex };
            auto&            door = GetDoorLocked(ref.GetFormID());
            door.hiddenParts |= hiddenParts;
            door.hiddenFramesLeft = kHiddenFrames;
        }
        return true;
    }

    void RememberLook(RE::TESObjectREFR& ref)
    {
        const auto* const model = GetModel(ref);
        const auto        pieces = model ? GetPieces(*model) : std::span<RE::NiTransform>{};

        std::scoped_lock lock{ g_mutex };
        if (auto& door = GetDoorLocked(ref.GetFormID()); door.openLook.empty()) {
            door.openLook.assign(pieces.begin(), pieces.end());
        }
    }

    void Remove(std::uint32_t formId)
    {
        std::uint64_t hiddenParts = 0;
        {
            std::scoped_lock lock{ g_mutex };
            const auto       door = std::ranges::find(g_doors, formId, &Door::formId);
            if (door == g_doors.end()) {
                return;
            }
            hiddenParts = door->hiddenParts;
            g_doors.erase(door);
            CountHeldLocked();
        }
        if (hiddenParts != 0) {
            (void)Engine::SetRefPartsHidden(RE::TESForm::LookupByID<RE::TESObjectREFR>(formId), false, hiddenParts);
        }
    }

    void Forget()
    {
        std::scoped_lock lock{ g_mutex };
        g_doors.clear();
        CountHeldLocked();
    }

    void OnFrame()
    {
        const auto* const main = RE::Main::GetSingleton();
        if (!main || main->quitGame || main->resetGame) {
            Forget();
            return;
        }
        std::vector<std::uint32_t> waiting;
        {
            std::scoped_lock lock{ g_mutex };
            for (const auto& door : g_doors) {
                if (door.model || door.hiddenFramesLeft != 0) {
                    waiting.push_back(door.formId);
                }
            }
        }
        std::ranges::for_each(waiting, Service);
    }
}
