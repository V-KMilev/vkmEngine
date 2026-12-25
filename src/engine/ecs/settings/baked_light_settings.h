#pragma once

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/// How finely the shadows and the sky that a bake lays on fixed meshes are kept.
struct BakedLightSettings {
    static constexpr float LEAST_DETAIL = 1.0f;
    static constexpr float MOST_DETAIL  = 32.0f;

    float detail = 8.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::BakedLightSettings)
    VKM_F(detail, BakedLightSettings::LEAST_DETAIL, BakedLightSettings::MOST_DETAIL, "Texels a meter of the baked shadows; twice the detail takes four times the memory")
VKM_REFLECT_END()
