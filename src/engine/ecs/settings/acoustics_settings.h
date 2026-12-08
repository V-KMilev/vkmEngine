#pragma once

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/// How the world's colliders change sounds: a sound is muffled by what stands between it and the ear, and rings in the room that the ear is in.
struct AcousticsSettings {
    bool  enabled = true;
    float reverb  = 1.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::AcousticsSettings)
    VKM_F(enabled, "Sound follows the colliders: muffled behind them, ringing in rooms")
    VKM_F(reverb, 0.0f, 2.0f, "Scales the room's reverberation; 0 keeps the muffling alone")
VKM_REFLECT_END()
