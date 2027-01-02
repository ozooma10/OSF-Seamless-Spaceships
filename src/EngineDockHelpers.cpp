#include "EngineBindings.h"

#include <cmath>
#include <cstring>

namespace OSF::Seamless::Engine
{
    namespace
    {
        // CommonLibSF has no types for the space module or for rays. Both are as the game's own callers use them.
        struct SpaceView
        {
            std::byte     unk00[0x50];   // 00
            std::uint32_t starSystemId;  // 50
        };
        static_assert(offsetof(SpaceView, starSystemId) == 0x50);

        struct SpaceModule
        {
            std::byte        unk00[0x58];  // 00
            const SpaceView* view;         // 58
        };
        static_assert(offsetof(SpaceModule, view) == 0x58);

        struct alignas(16) HavokPick
        {
            std::byte     unk00[0x70];           // 00
            Vec3          point;                 // 70
            std::byte     unk7C[0x4];            // 7C
            Vec3          normal;                // 80
            std::byte     unk8C[0xCC - 0x8C];    // 8C
            std::uint32_t hitFilter;             // CC
            std::byte     unkD0[0x10];           // D0
            void*         world;                 // E0, which the cast holds a reference to
            std::uint64_t layers;                // E8
            std::byte     unkF0[0x11];           // F0
            bool          mayRunOutOfTime;       // 101, and then misses
            std::byte     unk102[0xE];           // 102
        };
        static_assert(offsetof(HavokPick, normal) == 0x80 && offsetof(HavokPick, hitFilter) == 0xCC);
        static_assert(offsetof(HavokPick, world) == 0xE0 && offsetof(HavokPick, layers) == 0xE8);
        static_assert(offsetof(HavokPick, mayRunOutOfTime) == 0x101 && sizeof(HavokPick) == 0x110);
    }

    const TeleportRequestView* GetPendingTeleport(const RE::PlayerCharacter& player) noexcept
    {
        constexpr std::size_t kTeleportRequest = 0xA08;
        const auto* const     request = reinterpret_cast<const TeleportRequestView*>(
            reinterpret_cast<const std::byte*>(std::addressof(player)) + kTeleportRequest);
        return request->isPending != 0u && request->isLoadingScreenOnly == 0u ? request : nullptr;
    }

    RE::TESObjectCELL* GetGalaxyCell() noexcept
    {
        static REL::Relocation<RE::TESObjectCELL**> cell{ REL::ID(IDs::GalaxyCellPtr) };
        return *cell;
    }

    std::uint32_t GetActiveSystemId() noexcept
    {
        static REL::Relocation<const SpaceModule**> module{ REL::ID(IDs::SpaceModulePtr) };
        const auto* const                           view = *module ? (*module)->view : nullptr;
        return view ? view->starSystemId : 0u;
    }

    void UnloadOrbit() noexcept
    {
        using leaveOrbit_t = void (*)(RE::TES*, std::uint32_t);
        static REL::Relocation<leaveOrbit_t> leaveOrbit{ REL::ID(IDs::TES_LeaveOrbit) };
        if (auto* const tes = RE::TES::GetSingleton()) {
            leaveOrbit(tes, 0u);
        }
    }

    bool MoveRefInto(RE::TESObjectREFR& ref, const Vec3& pos, float yaw, RE::TESObjectCELL& cell)
    {
        // What the scripts' MoveTo and the console end up in. It has no return value.
        using moveRef_t = void (*)(RE::TESObjectREFR*, const RE::NiPoint3*, const RE::NiPoint3*, RE::TESObjectCELL*, RE::TESWorldSpace*);
        static REL::Relocation<moveRef_t> moveRef{ REL::ID(IDs::RefMoveToInternal) };
        const RE::NiPoint3                target = ToNiPoint3(pos);
        const RE::NiPoint3                angle{ 0.0f, 0.0f, yaw };
        moveRef(&ref, &target, &angle, &cell, nullptr);
        return ref.parentCell == &cell;
    }

    bool MoveIntoShip(RE::PlayerCharacter& player, RE::TESObjectREFR& ship)
    {
        // The game forgets a move that it has been asked for already, and waits forever for a ship that has gone.
        if (GetPendingTeleport(player) || ship.IsDeleted() || ship.IsDisabled()) {
            return false;
        }
        using moveTo_t = void (*)(RE::TESObjectREFR*, RE::TESObjectREFR*, float, float, float);
        static REL::Relocation<moveTo_t> moveTo{ REL::ID(IDs::RefMoveTo) };
        moveTo(&player, &ship, 0.0f, 0.0f, 0.0f);
        return GetPendingTeleport(player) != nullptr;
    }

    void SayCannotUse()
    {
        const auto* const setting = RE::GameSettingCollection::GetSingleton()->GetSetting("sFailedActivation");
        const auto        text = setting ? setting->GetString() : std::string_view{};
        if (!text.empty()) {
            RE::ShowHUDMessageEvent::GetEventSource()->Notify({ .text = text, .sound = {}, .canThrottle = true, .isWarning = false });
        }
    }

    bool RunTaskNow(void (*task)())
    {
        using RE::BSService::TaskQueue;
        static constexpr auto kIsInTask = [] { return TaskQueue::GetDrainOwnerThreadID() == ::GetCurrentThreadId(); };
        if (kIsInTask()) {
            // The game is emptying the queue on this thread already, and must not start over in the middle of that.
            task();
            return true;
        }
        static REL::Relocation<const std::uint32_t*> mainThreadId{ REL::ID(IDs::MainThreadId) };
        auto* const                                  queue = TaskQueue::GetSingleton();
        if (!queue || !TaskQueue::IsQueueEnabled() || ::GetCurrentThreadId() != *mainThreadId) {
            return false;
        }
        queue->AddTask([task]() {
            if (kIsInTask()) {
                task();
            }
        });
        using drain_t = void (*)(TaskQueue*);
        static REL::Relocation<drain_t> drain{ REL::ID(IDs::TaskQueue_DrainUntilEmpty) };
        drain(queue);
        return true;
    }

    void ShutTransitionDoor(RE::TESObjectREFR& door) noexcept
    {
        // Who used the door is what the game goes by when its closing animation ends. Without them it only shuts.
        using removeExtraData_t = bool (*)(RE::ExtraDataList*, RE::ExtraDataType, RE::TESObjectREFR*);
        static REL::Relocation<removeExtraData_t> removeExtraData{ REL::ID(IDs::ExtraDataListRemove) };
        if (door.extraDataList) {
            (void)removeExtraData(door.extraDataList.get(), RE::ExtraDataType::kOpenCloseActivateRef, nullptr);
        }
        (void)ClearDoorAnimInProgress(&door);
        (void)SetDoorOpenAnim(&door, false, true);

        // Nothing happens above to a door that has no 3D, but a save would still have it open.
        using clearOpenFlag_t = void (*)(RE::TESObjectREFR*, std::uint32_t);
        static REL::Relocation<clearOpenFlag_t> clearOpenFlag{ REL::ID(IDs::DoorClearOpenStateFlag) };
        clearOpenFlag(&door, 4u);
    }

    RayResult CastRay(RE::bhkWorld& world, const Ray& ray, RayTarget target) noexcept
    {
        constexpr std::uint32_t kAnyGroup = 0x60000u;
        constexpr std::uint64_t kFloorLayers = 0x1C02200Eull;  // of the ray that the game puts feet on the ground with
        constexpr std::uint64_t kBodyLayers = kFloorLayers | (1ull << 4u) | (1ull << 10u) | (1ull << 29u);  // clutter, props and large clutter
        constexpr std::uint32_t kLayerBits = 0x7Fu;

        using initPick_t = HavokPick* (*)(HavokPick*, std::uint32_t, const Vec3*, const Vec3*);
        using castRay_t = bool (*)(RE::bhkWorld*, HavokPick*);
        using release_t = void (*)(void*);
        static REL::Relocation<initPick_t> initPick{ REL::ID(IDs::HavokPickInit) };
        static REL::Relocation<castRay_t>  castRay{ REL::ID(IDs::HavokWorldCastRay) };
        static REL::Relocation<release_t>  release{ REL::ID(IDs::HavokReferencedObjectRelease) };

        HavokPick pick{};
        initPick(&pick, kAnyGroup, &ray.from, &ray.to);
        pick.layers = target == RayTarget::kFloor ? kFloorLayers : kBodyLayers;
        pick.mayRunOutOfTime = false;
        const bool isHit = castRay(&world, &pick);
        if (pick.world) {
            release(pick.world);
        }
        if (!isHit) {
            return std::nullopt;
        }
        return RayHit{ .point = pick.point, .normal = pick.normal, .layer = static_cast<std::uint8_t>(pick.hitFilter & kLayerBits) };
    }
}
