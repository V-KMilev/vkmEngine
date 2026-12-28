#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/component/light/shadow_distance.h"

namespace Vkm::Engine {

/**
 * @brief Fog that the scene's lights shine through.
 *
 * It is worked out in froxels, the cells of a 3D grid over the view.
 */
struct FogSettings {
    static constexpr float MAX_ANISOTROPY = 0.95f;  ///< At 1 and at -1 the phase function would divide zero by zero.

    static constexpr uint32_t FROXELS_X = 96;
    static constexpr uint32_t FROXELS_Y = 54;
    static constexpr uint32_t FROXELS_Z = 48;  ///< Their thickness grows exponentially with the distance.

    bool      enabled       = false;
    float     density       = 0.03f;
    float     height        = 5.0f;
    float     heightFalloff = 0.15f;
    float     anisotropy    = 0.7f;
    glm::vec3 albedo        = {0.8f, 0.85f, 1.0f};
    float     maxDistance   = DEFAULT_SHADOW_DISTANCE;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::FogSettings)
    VKM_F(enabled, "Fog scattering the scene's lights, thinning with height")
    VKM_F(density, 0.0f, 0.3f, "How thick it is where densest")
    VKM_F(height, -100.0f, 1000.0f, "The world height where it is densest")
    VKM_F(heightFalloff, 0.0f, 1.0f, "How fast it thins above Height")
    VKM_F(anisotropy, -FogSettings::MAX_ANISOTROPY, FogSettings::MAX_ANISOTROPY, "How much it scatters forward, toward the light")
    VKM_F_COLOR(albedo, "The tint of the light it scatters")
    VKM_F(maxDistance, 10.0f, 2000.0f, "How far from the eye it is drawn")
VKM_REFLECT_END()
