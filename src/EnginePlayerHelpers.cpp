#include "EngineBindings.h"

#include <atomic>
#include <cmath>
#include <cstring>

namespace OSF::Seamless::Engine
{
    namespace
    {
        std::atomic<bool> g_movementHelpersVerified{ false };

        // CommonLibSF has no layout for the controller yet, so its functions are looked up in the object's own vtable.
        [[nodiscard]] void* GetCharController(const RE::Actor& actor) noexcept
        {
            const auto* const process = actor.currentProcess;
            return process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
        }

        template <class Fn>
        [[nodiscard]] Fn GetControllerFunction(void* controller, std::size_t slot) noexcept
        {
            const auto address = reinterpret_cast<std::uintptr_t>(controller);
            if (!g_movementHelpersVerified.load(std::memory_order_acquire) || !ProbeReadable(address, sizeof(std::uintptr_t))) {
                return nullptr;
            }
            std::uintptr_t vtable = 0u;
            std::memcpy(&vtable, controller, sizeof(vtable));
            const auto entry = vtable + slot * sizeof(std::uintptr_t);
            if (vtable == 0u || !ProbeReadable(entry, sizeof(Fn))) {
                return nullptr;
            }
            Fn function = nullptr;
            std::memcpy(&function, reinterpret_cast<const void*>(entry), sizeof(function));
            return function;
        }

        [[nodiscard]] bool IsFinite(float x, float y, float z) noexcept
        {
            return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
        }
    }

    bool VerifyPlayerMovementHelpers() noexcept
    {
        const auto checkSlot = [](const char* label, std::size_t slot, std::uint64_t expectedId) noexcept {
            const auto     expected = REL::ID(expectedId).address();
            std::uintptr_t actual = 0u;
            if (VerifyVtableSlot(REL::ID(IDs::BhkCharProxyControllerVtable).address(), slot, expected, actual)) {
                return true;
            }
            REX::ERROR("[Player] Verification FAILED for {} slot {}: expected RVA 0x{:X}, got RVA 0x{:X}",
                label, slot, ToRva(expected), ToRva(actual));
            return false;
        };

        const auto     setPosition = REL::ID(IDs::Actor_SetPosition).address();
        const auto     callsite = REL::ID(IDs::MovePlayerToInteriorCell).address() + Offsets::kMoveIntFloorSnapSetPosOffset2;
        std::uintptr_t actual = 0u;
        const bool     setPositionVerified = VerifyCallRel32(callsite, setPosition, actual);
        if (!setPositionVerified) {
            REX::ERROR("[Player] Verification FAILED for Actor::SetPosition: expected RVA 0x{:X}, got RVA 0x{:X}",
                ToRva(setPosition), ToRva(actual));
        }

        const bool ok =
            setPositionVerified &&
            checkSlot("BhkCharProxy::GetLinearVelocity", Offsets::kBhkCharProxyGetLinearVelocitySlot, IDs::BhkCharProxyGetLinearVelocity) &&
            checkSlot("BhkCharProxy::SetLinearVelocity", Offsets::kBhkCharProxySetLinearVelocitySlot, IDs::BhkCharProxySetLinearVelocity);
        g_movementHelpersVerified.store(ok, std::memory_order_release);
        return ok;
    }

    std::optional<Vec3> GetActorVelocity(const RE::Actor& actor) noexcept
    {
        void* const controller = GetCharController(actor);
        const auto  getVelocity = GetControllerFunction<void (*)(void*, float*)>(controller, Offsets::kBhkCharProxyGetLinearVelocitySlot);
        if (!getVelocity) {
            return std::nullopt;
        }
        alignas(16) float velocity[4]{};
        getVelocity(controller, velocity);
        if (!IsFinite(velocity[0], velocity[1], velocity[2])) {
            return std::nullopt;
        }
        return Vec3{ velocity[0], velocity[1], velocity[2] };
    }

    bool SetActorVelocity(RE::Actor& actor, const Vec3& velocity) noexcept
    {
        void* const controller = GetCharController(actor);
        const auto  setVelocity = GetControllerFunction<void (*)(void*, const float*)>(controller, Offsets::kBhkCharProxySetLinearVelocitySlot);
        if (!setVelocity || !IsFinite(velocity.x, velocity.y, velocity.z)) {
            return false;
        }
        alignas(16) const float values[4] = { velocity.x, velocity.y, velocity.z, 0.0f };
        setVelocity(controller, values);
        return true;
    }

    bool SetPlayerPositionSafe(RE::PlayerCharacter* player, const RE::NiPoint3& pos) noexcept
    {
        if (!g_movementHelpersVerified.load(std::memory_order_acquire) || !player || !IsFinite(pos.x, pos.y, pos.z)) {
            return false;
        }
        static REL::Relocation<void (*)(RE::Actor*, const RE::NiPoint3*, bool)> setPosition{ REL::ID(IDs::Actor_SetPosition) };
        setPosition(player, &pos, true);
        return true;
    }
}
