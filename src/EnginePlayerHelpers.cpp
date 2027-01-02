#include "EngineBindings.h"

#include <cmath>
#include <cstring>

namespace OSF::Seamless::Engine
{
    namespace
    {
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
            if (!ProbeReadable(address, sizeof(std::uintptr_t))) {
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

        [[nodiscard]] float* FindFallStartZ(const RE::Actor& actor) noexcept
        {
            void* const controller = GetCharController(actor);
            if (!controller) {
                return nullptr;
            }
            const auto address = reinterpret_cast<std::uintptr_t>(controller) + Offsets::kBhkCharCtrlFallStartZ;
            return ProbeReadable(address, sizeof(float)) ? reinterpret_cast<float*>(address) : nullptr;
        }

        [[nodiscard]] bool IsFinite(float x, float y, float z) noexcept
        {
            return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
        }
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

    std::optional<float> GetFallStartZ(const RE::Actor& actor) noexcept
    {
        const auto* const fallStartZ = FindFallStartZ(actor);
        // 0 stands for no height.
        return fallStartZ && *fallStartZ != 0.0f && std::isfinite(*fallStartZ) ? std::optional{ *fallStartZ } : std::nullopt;
    }

    void SetFallStartZ(RE::Actor& actor, float z) noexcept
    {
        auto* const fallStartZ = FindFallStartZ(actor);
        if (fallStartZ && std::isfinite(z)) {
            *fallStartZ = z;
        }
    }

    bool SetActorPosition(RE::Actor* actor, const RE::NiPoint3& pos) noexcept
    {
        if (!actor || !IsFinite(pos.x, pos.y, pos.z)) {
            return false;
        }
        static REL::Relocation<void (*)(RE::Actor*, const RE::NiPoint3*, bool)> setPosition{ REL::ID(IDs::Actor_SetPosition) };
        setPosition(actor, &pos, true);
        return true;
    }

    void SetPlayerAutoMove(bool isOn) noexcept
    {
        constexpr std::ptrdiff_t            kAutoMove = 0xB0;
        static REL::Relocation<std::byte**> controls{ REL::ID(IDs::PlayerControlsPtr) };
        if (auto* const current = *controls) {
            *reinterpret_cast<bool*>(current + kAutoMove) = isOn;
        }
    }

    CameraView GetCameraView(RE::PlayerCharacter& player) noexcept
    {
        const auto        body = player.Get3D(false);
        const auto* const camera = RE::PlayerCamera::GetSingleton();
        if (!body || !camera || !camera->cameraRoot) {
            return {};
        }
        // Measured from the player's body, so that it does not matter where the scene has its origin.
        const auto  position = player.GetPosition();
        const auto& view = camera->cameraRoot->world;
        const auto& origin = body->world.translate;
        return {
            .camera = { position.x + view.translate.x - origin.x, position.y + view.translate.y - origin.y,
                position.z + view.translate.z - origin.z },
            .dir = { view.rotate[1][0], view.rotate[1][1], view.rotate[1][2] },
        };
    }
}
