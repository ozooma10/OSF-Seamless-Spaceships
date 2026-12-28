#include "OpenedDoors.h"

#include "EngineBindings.h"
#include "EngineSceneWalk.h"
#ifdef OSF_SHIP_PROFILE
#include "Trace.h"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

namespace OSF::Seamless::OpenedDoors
{
    namespace
    {
        // Where each piece of a door is on the one that it hangs from. The game's animation writes these for everything but
        // people, who have a rig for it.
        using Look = std::vector<RE::NiTransform>;

        struct Door
        {
            std::uint32_t         formId{ 0 };
            Look                  openLook{};        // empty while it is not known
            Look                  swingLook{};       // how far it had opened, if the player walked through before it was done
            Look                  gameLook{};        // where the game wants it while it swings on from there
            Look                  shownLook{};       // and where it was put instead
            double                swingsSinceMs{ 0.0 };
            const RE::NiAVObject* model{ nullptr };  // set while it is held in a look, and only to tell it from others
            int                   heldFrames{ 0 };
            int                   updates{ 0 };
            int                   putBack{ 0 };      // how often the game wanted to draw something else
            int                   calmFrames{ 0 };   // since then
            std::uint64_t         hiddenParts{ 0 };
            int                   hiddenFramesLeft{ 0 };

            [[nodiscard]] bool IsSwingingOn() const noexcept { return model && !swingLook.empty(); }

            void LetGo()
            {
                model = nullptr;
                swingLook.clear();
                gameLook.clear();
                shownLook.clear();
            }
        };
        // Models are updated on several threads, and a world can be torn down on another one. Never call the game while
        // holding the lock, because opening a door can update its model right there.
        std::mutex                 g_mutex;
        std::vector<Door>          g_doors;
        std::atomic<std::uint64_t> g_heldModels{ 0 };  // the bits of all that are held, which spares nearly all others the lock

        // Several models share each bit, so it can only tell that one is not held.
        [[nodiscard]] std::uint64_t ModelBit(const RE::NiAVObject* model)
        {
            return 1ull << ((reinterpret_cast<std::uintptr_t>(model) * 0x9E3779B97F4A7C15ull) >> 58);
        }

        // The model itself is left out, because that is where the door stands in the world.
        template <class Fn>
        void ForEachPiece(RE::NiAVObject& model, Fn&& visit)
        {
            Engine::WalkSceneGraphBounded(&model, [&](RE::NiAVObject& piece, int depth) {
                if (depth != 0) {
                    visit(piece);
                }
            });
        }

        [[nodiscard]] Look ReadLook(RE::NiAVObject* model)
        {
            Look look{};
            if (model && model->GetAsFadeNode()) {  // the only kind that ModelUpdate sees
                ForEachPiece(*model, [&](const RE::NiAVObject& piece) { look.push_back(piece.local); });
            }
            return look;
        }

        [[nodiscard]] bool IsSamePlace(const RE::NiTransform& a, const RE::NiTransform& b)
        {
            constexpr float kTolerance = 0.005f;  // meters, and for the axes and the size

            if (a.translate.GetDistance(b.translate) > kTolerance || std::fabs(a.scale - b.scale) > kTolerance) {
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

        // 1 once it stands open. An airlock shuts it 1.2 s after the player has gone through, so it has to be done by then.
        [[nodiscard]] float GetSwingShare(const Door& door)
        {
            constexpr double kSwingsOnMs = 900.0;
            const auto       share = static_cast<float>(std::clamp((Engine::NowMs() - door.swingsSinceMs) / kSwingsOnMs, 0.0, 1.0));
            return share * share * (3.0f - 2.0f * share);
        }

        [[nodiscard]] RE::NiTransform Blend(const RE::NiTransform& from, const RE::NiTransform& to, float share)
        {
            RE::NiTransform blended = to;
            RE::NiQuaternion::Slerp(from.rotate, to.rotate, share).ToMatrix(blended.rotate);
            blended.translate = from.translate + (to.translate - from.translate) * share;
            return blended;
        }

        void SetLook(RE::NiAVObject& model, const Look& look)
        {
            ForEachPiece(model, [piece = look.begin()](RE::NiAVObject& shown) mutable { shown.local = *piece++; });
        }

        // The game may first want it shut, and open only a few updates later. By then it has hardly moved.
        void SwingOn(Door& door, RE::NiAVObject& model, Look look)
        {
            if (look.size() != door.swingLook.size()) {
                return;
            }
            if (door.shownLook.empty() || !std::ranges::equal(look, door.shownLook, IsSamePlace)) {
                door.gameLook = std::move(look);
            }
            door.shownLook.clear();
            std::ranges::transform(door.swingLook, door.gameLook, std::back_inserter(door.shownLook),
                [share = GetSwingShare(door)](const auto& from, const auto& to) { return Blend(from, to, share); });
            SetLook(model, door.shownLook);
        }

        void PutBack(RE::NiAVObject& model)
        {
#ifdef OSF_SHIP_PROFILE
            const Bench::Scope heldDoorTime{ Bench::Kind::kHeldDoor };
#endif
            std::scoped_lock lock{ g_mutex };
            const auto       door = std::ranges::find(g_doors, &model, &Door::model);
            if (door == g_doors.end()) {
                return;
            }
            auto look = ReadLook(&model);
            if (door->IsSwingingOn()) {
                SwingOn(*door, model, std::move(look));
                return;
            }
            if (look.size() != door->openLook.size()) {
                return;
            }
            ++door->updates;
            if (std::ranges::equal(look, door->openLook, IsSamePlace)) {
                return;
            }
            SetLook(model, door->openLook);
            ++door->putBack;
            door->calmFrames = 0;
        }

        // The last step before a model is drawn: it works out where its pieces are in the world. Which of the three it is
        // depends on what has moved.
        template <std::size_t Slot>
        struct ModelUpdate
        {
            static void* Modified(RE::BSFadeNode* model, RE::NiUpdateData* data)
            {
                if ((g_heldModels.load(std::memory_order_relaxed) & ModelBit(model)) != 0) {
                    PutBack(*model);
                }
                return Original(model, data);
            }

            static inline REL::THookVFT Original{ RE::VTABLE::BSFadeNode[0], Slot, Modified };
        };

        [[nodiscard]] Door& GetDoorLocked(std::uint32_t formId)
        {
            const auto door = std::ranges::find(g_doors, formId, &Door::formId);
            return door != g_doors.end() ? *door : g_doors.emplace_back(Door{ .formId = formId });
        }

        void NoteHeldModelsLocked()
        {
            std::uint64_t held = 0;
            for (const auto& door : g_doors) {
                held |= door.model ? ModelBit(door.model) : 0;
            }
            g_heldModels.store(held, std::memory_order_relaxed);
        }

        // Returns false when neither its open look nor a swing to carry on with is known, or both belong to another model.
        [[nodiscard]] bool Hold(RE::TESObjectREFR& ref)
        {
            const auto model = ref.Get3D(false);
            const auto pieceCount = ReadLook(model.get()).size();

            std::scoped_lock lock{ g_mutex };
            auto&            door = GetDoorLocked(ref.GetFormID());
            const bool       swingsOn = pieceCount != 0 && pieceCount == door.swingLook.size();
            auto             swingLook = std::exchange(door.swingLook, {});
            door.LetGo();
            if (swingsOn) {
                door.swingLook = std::move(swingLook);
                door.swingsSinceMs = Engine::NowMs();
            }
            door.model = swingsOn || (pieceCount != 0 && pieceCount == door.openLook.size()) ? model.get() : nullptr;
            door.heldFrames = door.updates = door.putBack = door.calmFrames = 0;
            NoteHeldModelsLocked();
            return door.model != nullptr;
        }

        // Nothing updates a door that has settled, so every step of the way has to.
        void ServiceSwing(RE::NiAVObject& model, std::uint32_t formId)
        {
            Engine::UpdateNow(model);  // see ModelUpdate

            std::scoped_lock lock{ g_mutex };
            const auto       door = std::ranges::find(g_doors, formId, &Door::formId);
            if (door == g_doors.end() || GetSwingShare(*door) < 1.0f) {
                return;
            }
            door->LetGo();
            NoteHeldModelsLocked();
            REX::DEBUG("[Ship] Bay door 0x{:08X} has finished opening after the player went through", formId);
        }

        void Service(std::uint32_t formId)
        {
            constexpr int kCalmFrames = 10;
            constexpr int kMostHeldFrames = 60;

            auto* const ref = RE::TESForm::LookupByID<RE::TESObjectREFR>(formId);
            const auto  model = ref && !ref->IsDisabled() && !ref->IsDeleted() ? ref->Get3D(false) : nullptr;
            const bool  opening = model && Engine::GetDoorOpenState(ref) == DoorOpenState::kOpening;

            Door          released{};
            bool          swingsOn = false;
            std::uint64_t partsToShow = 0;
            {
                std::scoped_lock lock{ g_mutex };
                const auto       door = std::ranges::find(g_doors, formId, &Door::formId);
                if (door == g_doors.end()) {
                    return;
                }
                if (door->hiddenFramesLeft != 0 && (!model || (!opening && --door->hiddenFramesLeft == 0))) {
                    door->hiddenFramesLeft = 0;
                    partsToShow = std::exchange(door->hiddenParts, 0);
                }
                swingsOn = door->IsSwingingOn() && door->model == model.get();
                if (door->model && !swingsOn) {
                    // Counted from its first update on. The game may stop updating a door that has settled.
                    door->calmFrames += door->updates != 0 ? 1 : 0;
                    if (model.get() != door->model || door->calmFrames == kCalmFrames || ++door->heldFrames == kMostHeldFrames) {
                        released = *door;
                        door->LetGo();
                        NoteHeldModelsLocked();
                    }
                }
            }
            if (!model) {
                return;
            }
            if (partsToShow != 0) {
                (void)Engine::SetRefPartsHidden(ref, false, partsToShow);
            }
            if (swingsOn) {
                ServiceSwing(*model, formId);
            }
            if (released.model) {
                if (released.putBack != 0 && released.calmFrames < kCalmFrames) {
                    REX::WARN("[Ship] Bay door 0x{:08X} looks shut although the way through it is open", formId);
                } else {
                    REX::DEBUG("[Ship] Bay door 0x{:08X} kept its open look, put back in {} of {} updates",
                        formId, released.putBack, released.updates);
                }
            }
        }

        void HideWhileOpening(RE::TESObjectREFR& ref)
        {
            constexpr int    kHiddenFrames = 2;
            const auto       hiddenParts = Engine::SetRefPartsHidden(&ref, true);
            std::scoped_lock lock{ g_mutex };
            auto&            door = GetDoorLocked(ref.GetFormID());
            door.hiddenParts |= hiddenParts;
            door.hiddenFramesLeft = kHiddenFrames;
        }
    }

    bool AreHooksInstalled()
    {
        using namespace Engine::Offsets;
        return Engine::AreInstalled<ModelUpdate<kFadeNodeUpdateVtableSlot>, ModelUpdate<kFadeNodeUpdateMovingVtableSlot>,
            ModelUpdate<kFadeNodeUpdateRigidVtableSlot>>();
    }

    bool Open(RE::TESObjectREFR& ref)
    {
        const bool isHeld = Hold(ref);  // first, because opening it can already update the model
        (void)Engine::ClearDoorAnimInProgress(&ref);
        if (Engine::GetDoorOpenState(&ref) == DoorOpenState::kOpen) {
            (void)Engine::SetDoorOpenAnim(&ref, false, true);  // or its animation may take it for open and do nothing
        }
        if (!Engine::SetDoorOpenAnim(&ref, true, true)) {
            Remove(ref.GetFormID());
            return false;
        }
        if (isHeld) {
            // The move has shown it shut already, and its next update only comes after this picture.
            if (const auto model = ref.Get3D(false)) {
                Engine::UpdateNow(*model);  // see ModelUpdate
            }
        } else {
            HideWhileOpening(ref);
            REX::DEBUG("[Ship] Bay door 0x{:08X} is hidden until its open look is known", ref.GetFormID());
        }
        return true;
    }

    void RememberLook(RE::TESObjectREFR& ref)
    {
        auto             look = ReadLook(ref.Get3D(false).get());
        std::scoped_lock lock{ g_mutex };
        auto&            door = GetDoorLocked(ref.GetFormID());
        if (door.IsSwingingOn()) {
            door.swingLook = std::move(look);
        } else if (door.openLook.empty()) {
            door.openLook = std::move(look);
        }
    }

    void RememberSwing(RE::TESObjectREFR& ref)
    {
        auto             look = ReadLook(ref.Get3D(false).get());
        std::scoped_lock lock{ g_mutex };
        GetDoorLocked(ref.GetFormID()).swingLook = std::move(look);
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
            NoteHeldModelsLocked();
        }
        if (hiddenParts != 0) {
            (void)Engine::SetRefPartsHidden(RE::TESForm::LookupByID<RE::TESObjectREFR>(formId), false, hiddenParts);
        }
    }

    void Forget()
    {
        std::scoped_lock lock{ g_mutex };
        g_doors.clear();
        NoteHeldModelsLocked();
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
