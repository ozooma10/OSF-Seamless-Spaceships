#include "Locomotion.h"

namespace OSF::Seamless
{
    const OSFLocomotionAPIv1* GetLocomotion() noexcept
    {
        static const auto* const locomotion = []() -> const OSFLocomotionAPIv1* {
            const HMODULE module = ::GetModuleHandleW(L"OSF Locomotion.dll");
            if (!module) {
                return nullptr;
            }
            const auto request = reinterpret_cast<OSF_RequestLocomotionAPI_t>(
                ::GetProcAddress(module, "OSF_RequestLocomotionAPI"));
            const auto* const api = request ? request(OSF_LOCOMOTION_API_VERSION_1) : nullptr;
            return OSF_IsLocomotionAPIv1(api) ? api : nullptr;
        }();
        return locomotion;
    }
}
