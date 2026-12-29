#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief How the sky looks and lights the scene at night.
 *
 * It fades in while the sun crosses TWILIGHT_DEGREES around the horizon.
 */
struct NightSkySettings {
    glm::vec3 radiance      = {0.004f, 0.006f, 0.014f};
    float     moonIntensity = 1.2f;

    // The key light once the sun is down.
    glm::vec3 moonlightColor     = {0.55f, 0.65f, 1.0f};
    float     moonlightIntensity = 0.12f;

    static constexpr float TWILIGHT_DEGREES = 8.0f;  ///< Above and below the horizon.

    static constexpr float MOON_TILT           = 15.0f;   ///< In degrees, over the point opposite the sun.
    static constexpr float MOON_ANGULAR_RADIUS = 0.03f;   ///< In radians.
    static constexpr float STAR_INTENSITY      = 3.0f;
    static constexpr float STAR_DENSITY        = 140.0f;  ///< A higher value gives more and smaller stars.
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::NightSkySettings)
    VKM_F_COLOR(radiance, "Lights the scene after dark, so night is dark, not black")
    VKM_F(moonIntensity, 0.0f, 10.0f, "How bright the moon looks; its halo follows")
    VKM_F(moonlightColor, "The key light's color after dark")
    VKM_F(moonlightIntensity, 0.0f, 2.0f, "How much the moon lights the world")
VKM_REFLECT_END()
