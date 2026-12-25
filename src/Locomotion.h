#pragma once

#include "OSF/LocomotionAPI.h"

namespace OSF::Seamless
{
    // OSF Locomotion owns the player's rig and walking speed. Null when it is missing or too old. It exports its API at
    // kPostPostDataLoad and the first answer is kept, so do not ask earlier.
    [[nodiscard]] const OSFLocomotionAPIv1* GetLocomotion() noexcept;
}
