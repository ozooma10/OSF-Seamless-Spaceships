#include "EngineBindings.h"
#include "Trace.h"

#include "CrashNotes.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>

namespace
{
    using namespace OSF::Seamless;

    // Independent of the bay scan, which requires a landed ship and an exterior player.
    bool ReadShipLocation(Bench::ShipLocation& result)
    {
        auto* const player = RE::PlayerCharacter::GetSingleton();
        const auto* const cell = player ? player->parentCell : nullptr;
        if (!cell) {
            return false;
        }
        result = {};
        result.cell = cell->GetFormID();
        result.attached = cell->IsAttached();
        result.player3D = player->Get3D(false) != nullptr;
        const auto pos = player->GetPosition();
        result.x = pos.x;
        result.y = pos.y;
        result.z = pos.z;
        if (Engine::ClassifyInteriorCell(cell) == InteriorCellKind::kSpaceshipInterior) {
            if (const auto ship = Engine::GetShipOfCell(cell)) {
                result.occupantShip = ship->GetFormID();
            }
        }
        if (const auto home = Engine::GetPlayerHomeShipSafe(player)) {
            result.home = home->GetFormID();
            if (const auto base = home->GetBaseObject()) {
                result.base = base->GetFormID();
            }
            result.home3D = home->Get3D(false) != nullptr;
            result.inSpace = home->IsInSpace(true);
            result.landed = home->IsSpaceshipLanded();
            result.docked = home->IsSpaceshipDocked();
            if (result.docked) {
                if (const auto* partner = Engine::GetDockedPartnerShipRef(home.get())) {
                    result.partner = partner->GetFormID();
                }
            }
            if (const auto* name = home->GetDisplayFullName()) {
                const auto size = strnlen_s(name, sizeof(result.name));
                if (size == sizeof(result.name)) {
                    return false;
                }
                std::memcpy(result.name, name, size);
            }
        }
        return true;
    }

    // A ladder hatch can face any way in its bay, so its direction is the one to the ramp.
    [[nodiscard]] float FindYawToRamp(RE::TESObjectREFR& hatch, RE::TESObjectREFR& ship)
    {
        const auto        found = Engine::FindBayRamp(hatch, &ship);
        const auto* const ramp = found ? RE::TESForm::LookupByID<RE::TESObjectREFR>(found->refFormId) : nullptr;
        if (!ramp) {
            return hatch.GetAngleZ();
        }
        const auto away = ramp->GetPosition() - hatch.GetPosition();
        return Forward2DToYaw({ away.x, away.y });
    }

    [[nodiscard]] Vec2 GetWayOut(const Bench::Capture& capture)
    {
        return IsLandingHatch(capture.base) ? YawToForward2D(capture.yaw) :
                                              DoorThinAxis2D(GetShipDoorArchetypeGeometry(capture.base).thinAxis, capture.yaw);
    }

    // The mod moves the lid of a hatch itself, and the game never hears of it. So this goes by where its pieces are, against
    // where they were when this hatch was first seen, at rest.
    [[nodiscard]] DoorOpenState ReadDoor(RE::TESObjectREFR& door)
    {
        const auto base = door.GetBaseObject();
        if (!base || !IsLandingHatch(base->GetFormID())) {
            return Engine::GetDoorOpenState(&door);
        }
        constexpr float                                  kAjarMeters = 0.05f;
        static std::unordered_map<std::uint32_t, float> shutPoses;
        const float                                      pose = Engine::MeasureDoorPose(door);
        if (pose == 0.0f) {
            return DoorOpenState::kClosed;  // not loaded
        }
        const float shutPose = shutPoses.try_emplace(door.GetFormID(), pose).first->second;
        return std::abs(pose - shutPose) > kAjarMeters ? DoorOpenState::kOpen : DoorOpenState::kClosed;
    }

    // What a mod adds to a bay to be used, such as the console of a ramp. The host finds it in the log by its base form.
    void LogModdedSwitches(const RE::TESObjectREFR& door, RE::TESObjectREFR& ship)
    {
        constexpr float     kBayMeters = 10.0f;
        const auto          pos = door.GetPosition();
        const RE::NiPoint3A center{ pos.x, pos.y, pos.z };
        for (const auto* const cell : Engine::CollectLandedShipCells(&ship, door.parentCell->cellWorldspace, door.parentCell)) {
            cell->ForEachReferenceInRange(center, kBayMeters, [](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                const auto base = ref->IsDisabled() || ref->IsDeleted() ? nullptr : ref->GetBaseObject();
                if (base && base->Is(RE::FormType::kACTI) && base->GetFormID() >> 24 != 0u) {
                    REX::INFO("Switch 0x{:08X} base=0x{:08X}", ref->GetFormID(), base->GetFormID());
                }
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
    }

    // Requested once during setup, outside the measurement windows. Resolve the
    // generated door pair from the current home ship even with the mod absent.
    bool FindBay(Bench::Capture& result)
    {
        auto* const player = RE::PlayerCharacter::GetSingleton();
        if (!player || !player->parentCell || player->parentCell->IsInterior()) {
            return false;
        }
        const auto home = Engine::GetPlayerHomeShipSafe(player);
        if (!home || home->IsDisabled() || !home->Get3D(false)) {
            return false;
        }
        for (auto* cell : Engine::CollectLandedShipCells(home.get(), player->parentCell->cellWorldspace, player->parentCell)) {
            bool found = false;
            cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
                using enum RE::BSContainer::ForEachResult;
                if (!ref || ref->IsDisabled() || ref->IsDeleted()) {
                    return kContinue;
                }
                const auto base = ref->GetBaseObject();
                if (!base || !base->Is(RE::FormType::kDOOR) ||
                    (base->GetFormID() != 0x144F86 && base->GetFormID() != 0x1721E1 && base->GetFormID() != 0x16C025)) {
                    return kContinue;
                }
                Engine::DoorInfo info;
                if (!Engine::InspectDoor(ref.get(), info) || Engine::GetShipOfCell(info.destCell).get() != home.get()) {
                    return kContinue;
                }
                const auto linked = Engine::ResolveLinkedDoor(info.linkedDoorHandle);
                if (!linked) {
                    return kContinue;
                }
                result.ship = home->GetFormID();
                result.base = info.baseFormId;
                result.templateId = home->GetBaseObject() ? home->GetBaseObject()->GetFormID() : 0;
                result.outside = info.doorFormId;
                result.inside = linked->GetFormID();
                result.cell = info.destCellFormId;
                result.x = info.doorPos.x;
                result.y = info.doorPos.y;
                result.z = info.doorPos.z;
                result.yaw = info.doorRot.z;
                result.seat = 0;
                if (IsLandingHatch(info.baseFormId)) {
                    const auto       ramp = Engine::FindBayRamp(*ref, home.get());
                    const auto       in = linked->GetPosition();
                    const auto&      landing = info.destPos;
                    result.yaw = FindYawToRamp(*ref, *home);
                    REX::INFO("Hatch ramp=0x{:08X} inside=({:.3f},{:.3f},{:.3f}) landing=({:.3f},{:.3f},{:.3f}) turned={:.4f}",
                        ramp ? ramp->refFormId : 0u, in.x, in.y, in.z, landing.x, landing.y, landing.z,
                        ref->GetAngleZ() - linked->GetAngleZ());
                }
                LogModdedSwitches(*ref, *home);
                found = true;
                return kStop;
            });
            if (found) {
                return true;
            }
        }
        return false;
    }

    // A generated seat has a different reference in every run. The host has
    // already saved the bay coordinates when it requests the seat's position.
    bool FindSeat(Bench::Capture& result)
    {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cell = player ? player->parentCell : nullptr;
        auto* const pilotSeat = RE::TESForm::LookupByID<RE::BGSKeyword>(0x5627);  // SpaceshipCockpitPilotSeat
        if (!cell || cell->GetFormID() != result.cell || !pilotSeat) {
            return false;
        }
        result.seat = 0;
        cell->ForEachReference([&](const RE::NiPointer<RE::TESObjectREFR>& ref) {
            using enum RE::BSContainer::ForEachResult;
            const auto base = ref ? ref->GetBaseObject() : nullptr;
            if (!base || !base->Is(RE::FormType::kFURN) || ref->IsDisabled() || ref->IsDeleted() || !ref->HasKeyword(pilotSeat)) {
                return kContinue;
            }
            const auto pos = ref->GetPosition();
            result.seat = ref->GetFormID();
            result.x = pos.x;
            result.y = pos.y;
            result.z = pos.z;
            result.yaw = ref->GetAngleZ();
            return kStop;
        });
        return result.seat != 0;
    }

    // A permanent task runs several times per frame. Coalesce as in the
    // plugin and timestamp only work actually executed in the game drain.
    std::atomic<bool> g_pending{ false };
    using Queue = RE::BSService::TaskQueue;

    // Sample only on request. The host never gets engine pointers.
    void ReadCamera(Bench::Capture& capture)
    {
        const auto* camera = RE::PlayerCamera::GetSingleton();
        if (!camera || !camera->currentState) {
            InterlockedExchange(&capture.request, -1);
            return;
        }
        const auto index = [camera](const void* state) {
            for (std::uint32_t i = 0; i < RE::CameraState::kTotal; ++i) {
                if (camera->cameraStates[i] == state) {
                    return i;
                }
            }
            return static_cast<std::uint32_t>(RE::CameraState::kTotal);
        };
        const auto stack = camera->stateStack.GetStates();
        capture.camera = index(camera->currentState);
        capture.stackDepth = static_cast<std::uint32_t>(stack.size());
        capture.stackTop = stack.empty() ? RE::CameraState::kTotal : index(stack.back());
        InterlockedExchange(&capture.request, 5);
    }

    // During a stationary bay comparison the tick's otherwise unused duration
    // holds the observed state. Never infer an unload from a missing cell.
    std::uint32_t ReadBayState(const Bench::Capture& capture)
    {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* camera = RE::PlayerCamera::GetSingleton();
        const auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(capture.cell);
        auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.outside);
        if (!player || !player->parentCell || player->parentCell->IsInterior() || !cell || !door ||
            !camera || !camera->IsInFirstPerson()) {
            return 0;
        }
        const auto pos = player->GetPosition();
        static const auto origin = pos;
        static const auto yaw = player->GetAngleZ();
        static const auto pitch = player->GetAngleX();
        if (pos.GetDistance(origin) > 0.05f || std::abs(WrapAnglePi(player->GetAngleZ() - yaw)) > 0.01f ||
            std::abs(player->GetAngleX() - pitch) > 0.01f) {
            return 0;
        }
        const auto state = Engine::GetDoorOpenState(door);
        const bool mounted = Engine::CellHasMountedSubScene(cell);
        if (state == DoorOpenState::kOpen && mounted) {
            return 1;
        }
        return state == DoorOpenState::kClosed ? (mounted ? 2 : 3) : 0;
    }

    // For a moving player the tick stores the door state, mount bit and two signed
    // centimetre coordinates in the bay's frame. Keep the ordinary DLL unmodified.
    // Request 11 only watches, 12 walks the player aboard and 15 back out.
    std::uint32_t ReadCourse(Bench::Capture& capture, LONG request)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* cell = RE::TESForm::LookupByID<RE::TESObjectCELL>(capture.cell);
        auto* door = RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.outside);
        const bool valid = player && player->parentCell && cell && door && !Engine::IsWorldGoingAway();
        const bool inside = valid && player->parentCell == cell;
        const bool outside = valid && !player->parentCell->IsInterior();
        std::atomic_ref(capture.stackDepth).store(outside && player->crosshairRef == door ? 1u : 0u);
        // Background course uses the game's auto-move, just as on the approach to a ladder.
        static bool walking = false;
        static double deadline = 0.0;
        const bool    move = request != 11;
        if (!move) {
            deadline = 0.0;
        } else if (deadline == 0.0) {
            deadline = Engine::NowMs() + 16000.0;
        }
        const bool walk = move && (request == 15 ? inside : outside) && Engine::NowMs() < deadline;
        if (walking != walk) {
            Engine::SetPlayerAutoMove(walk);
            walking = walk;
        }
        if (!outside) {
            return inside ? 7u : 0u;
        }
        const auto pos = player->GetPosition();
        const auto out = DoorThinAxis2D(GetShipDoorArchetypeGeometry(capture.base).thinAxis, capture.yaw);
        const float x = pos.x - capture.x;
        const float y = pos.y - capture.y;
        const auto cm = [](float meters) {
            return static_cast<std::uint32_t>(std::clamp(std::lround(meters * 100) + 8192L, 0L, 16383L));
        };
        return (cm(x * out.x + y * out.y) << 18) | (cm(x * out.y - y * out.x) << 4) |
               (Engine::CellHasMountedSubScene(cell) ? 8u : 0u) |
               static_cast<std::uint32_t>(Engine::GetDoorOpenState(door));
    }

    // The test ships land in good air. This gives the game's own rule for breathable air the terms of one that does not hold
    // there, so to everything that asks, the air is unsafe.
    void SetGoodAir(bool isGood)
    {
        auto* const breathable = RE::TESForm::LookupByID<RE::BGSConditionForm>(0x23C7B8);  // ENV_CND_InBreathableAtmosphere_Any
        const auto* const never = RE::TESForm::LookupByID<RE::BGSConditionForm>(0x4787B);  // ENV_CND_OnExtremePlanet_Corrosive
        if (breathable && never) {
            static auto* const own = breathable->conditions.head;
            breathable->conditions.head = isGood ? own : never->conditions.head;
        }
    }

    [[nodiscard]] std::uint32_t Pack(float meters, float unit, long half)
    {
        return static_cast<std::uint32_t>(std::clamp(std::lround(meters / unit) + half, 0L, 2 * half - 1));
    }

    // Where Sarah is while she follows the player outdoors. 11 bits for how far out from the door in 2 cm, then 8 for how far
    // to the side in 4 cm. Small numbers say why she cannot be seen.
    [[nodiscard]] std::uint32_t ReadCompanion(const RE::Actor* sarah, const Bench::Capture& capture, Vec2 axis)
    {
        if (!sarah || sarah->IsDisabled() || !sarah->parentCell || sarah->parentCell->IsInterior()) {
            return !sarah ? 1u : sarah->IsDisabled() ? 2u : !sarah->parentCell ? 3u : 4u;
        }
        const auto  pos = sarah->GetPosition();
        const float x = pos.x - capture.x;
        const float y = pos.y - capture.y;
        return Pack(x * axis.x + y * axis.y, 0.02f, 1024L) | Pack(x * axis.y - y * axis.x, 0.04f, 128L) << 11;
    }

    // For a bay that is used as an airlock. Three bits each for the ramp, the outside and the inside door. Then whether the
    // player counts as inside an airlock, is aboard, whether the air at the door is unsafe and whether all this could be
    // read. Aboard one bit for whether Sarah is still outside. Outdoors 11 bits for how far the player is out from the door
    // in 2 cm, and 8 bits for how high in 4 cm.
    std::uint32_t ReadAirlock(Bench::Capture& capture, bool isAirGood)
    {
        SetGoodAir(isAirGood);
        auto* const player = RE::PlayerCharacter::GetSingleton();
        auto* const outside = RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.outside);
        auto* const inside = RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.inside);
        if (!player || !player->parentCell || !outside || !inside || Engine::IsWorldGoingAway()) {
            return 0u;
        }
        if (const auto found = Engine::FindBayRamp(*outside, RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.ship))) {
            capture.seat = found->refFormId;
            // Sarah only if nobody else is there
            auto onRamp = Engine::FindBayVisitors(*found).onRamp;
            std::ranges::partition(onRamp, [](const auto& visitor) { return visitor.formId != 0x5986u; });
            std::atomic_ref(capture.stackTop).store(onRamp.empty() ? 0u : onRamp.front().formId);
        }
        auto* const ramp = RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.seat);
        if (!ramp) {
            return 0u;
        }
        const auto axis = GetWayOut(capture);
        // The mod asks about the air at the door. This is to compare it with the air around the player.
        auto* const                sarah = RE::TESForm::LookupByID<RE::Actor>(0x5986);
        const std::uint32_t        companion = ReadCompanion(sarah, capture, axis);
        static std::uint32_t       lastPlace = 0u;
        if (const std::uint32_t place = (std::min)(companion, 5u); std::exchange(lastPlace, place) != place) {
            REX::INFO("Sarah is now {}", place == 5u ? "outside" : place == 4u ? "indoors" : "gone");
        }
        // The highest bit but one says whether Sarah counts as inside an airlock.
        std::atomic_ref(capture.stackDepth).store((Engine::IsAirUnsafeAt(*player) ? 1u : 0u) | companion << 1 |
                                                  (sarah && Engine::IsInsideAirlock(*sarah) ? 0x40000000u : 0u));
        std::uint32_t sample = static_cast<std::uint32_t>(Engine::GetDoorOpenState(ramp)) |
                               static_cast<std::uint32_t>(ReadDoor(*outside)) << 3 |
                               static_cast<std::uint32_t>(ReadDoor(*inside)) << 6 |
                               (Engine::IsInsideAirlock(*player) ? 0x200u : 0u) | (Engine::IsAirUnsafeAt(*outside) ? 0x800u : 0u) | 0x1000u;
        if (player->parentCell->IsInterior()) {
            return sample | 0x400u | (companion > 4u ? 0x2000u : 0u);
        }
        const auto pos = player->GetPosition();
        sample |= Pack((pos.x - capture.x) * axis.x + (pos.y - capture.y) * axis.y, 0.02f, 1024L) << 13;
        return sample | Pack(pos.z - capture.z, 0.04f, 128L) << 24;
    }

    // Everyone else who uses a door of the bay, and when Sarah goes in or out. For the log only.
    struct WatchDoors
    {
        static bool Modified(void* door, Engine::DoorActivateParamsView* params)
        {
            const auto* const ref = params ? params->doorRef : nullptr;
            const auto* const who = params ? params->activator : nullptr;
            if (ref && who && who != RE::PlayerCharacter::GetSingleton() &&
                (ref->GetFormID() == Bench::g_capture->outside || ref->GetFormID() == Bench::g_capture->inside)) {
                REX::INFO("0x{:08X} uses bay door 0x{:08X} from {}", who->GetFormID(), ref->GetFormID(),
                    who->parentCell && who->parentCell->IsInterior() ? "indoors" : "outside");
            }
            return Original(door, params);
        }

        static inline REL::THookVFT Original{ RE::VTABLE::TESObjectDOOR[11], Engine::Offsets::kDoorActivateVtableSlot, Modified };
    };

    // Presses the outside door as the E key does. Activating it by console or script leaves out the game's wait after a door,
    // in which it does not save.
    bool PressOutsideDoor(const Bench::Capture& capture)
    {
        auto* const player = RE::PlayerCharacter::GetSingleton();
        auto* const door = RE::TESForm::LookupByID<RE::TESObjectREFR>(capture.outside);
        return player && door && Engine::UseAsPlayer(*player, *door);
    }

    void Observe() noexcept
    {
        auto* const queue = Queue::GetSingleton();
        if (!queue || !Queue::IsQueueEnabled() || Queue::GetDrainOwnerThreadID() == GetCurrentThreadId() ||
            g_pending.exchange(true)) {
            return;
        }
        try {
            queue->AddTask([]() noexcept {
                struct Reset
                {
                    ~Reset() { g_pending = false; }
                } reset;
                if (Queue::GetDrainOwnerThreadID() != GetCurrentThreadId()) {
                    return;
                }
                const auto now = Bench::Now();
                auto& capture = *Bench::g_capture;
                const auto request = InterlockedCompareExchange(&capture.request, 2, 1);
                if (request == 11 || request == 12 || request == 15) {
                    const auto sample = ReadCourse(capture, request);
                    Bench::Record({ now, sample, Bench::Kind::kTick });
                    std::atomic_ref(capture.camera).store(sample);
                    return;
                }
                const auto state = request == 10 ? ReadBayState(capture) : request == 13 || request == 14 ? ReadAirlock(capture, request == 13) : 0u;
                Bench::Record({ now, state, Bench::Kind::kTick });
                if (request == 10 || request == 13 || request == 14) {
                    std::atomic_ref(capture.camera).store(state);
                    return;
                }
                if (request == 4) {
                    ReadCamera(capture);
                    return;
                }
                // While the hatch opens, remember whether a traversal actually began.
                if (request == 8) {
                    const auto* player = RE::PlayerCharacter::GetSingleton();
                    if (player && player->unk10A8 != 0u) {
                        InterlockedCompareExchange(&capture.request, 9, 8);
                    }
                    return;
                }
                if (request == 16) {
                    // Answered before the press, so that it cannot happen twice.
                    InterlockedExchange(&capture.request, 17);
                    REX::INFO("Pressed bay door 0x{:08X}, accepted={}", capture.outside, PressOutsideDoor(capture));
                    return;
                }
                if (request == 18) {
                    InterlockedExchange(&capture.request, ReadShipLocation(capture.location) ? 19 : -2);
                    return;
                }
                if (request != 1 && request != 6) {
                    return;
                }
                try {
                    const auto status = request == 1 ? (FindBay(capture) ? 3 : -1) : (FindSeat(capture) ? 7 : -1);
                    InterlockedExchange(&capture.request, status);
                } catch (const std::exception& error) {
                    REX::ERROR("[Bench] Ship lookup failed: {}", error.what());
                    InterlockedExchange(&capture.request, -2);
                }
            });
        } catch (const std::bad_alloc&) {
            InterlockedExchange(&Bench::g_capture->request, -2);
            g_pending = false;
        }
    }
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    SFSE::Init(sfse);
    if (!Bench::Start(L"ShipObserver")) {
        return false;
    }
    Bench::CrashNotes::Start();
    const auto* messaging = SFSE::GetMessagingInterface();
    return messaging && messaging->RegisterListener([](SFSE::MessagingInterface::Message* message) {
        if (message && message->type == SFSE::MessagingInterface::kPostPostDataLoad) {
            if (const auto* tasks = SFSE::GetTaskInterface()) {
                tasks->AddPermanentTask(Observe);
            }
        }
    });
}
