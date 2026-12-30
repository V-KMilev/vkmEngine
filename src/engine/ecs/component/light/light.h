#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "ecs/component/light/shadow_distance.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/// The kinds of light.
enum class LightType {
    Directional = 0,
    Point       = 1,
    Spot        = 2,
    Count
};

/// Which shadows a light casts.
enum class LightShadows : uint8_t {
    None,
    Live,   ///< Drawn anew each frame.
    Baked,  ///< For a light that never moves or changes. The shadows of fixed meshes are in their lightmaps, and moving objects cast live ones.
    Count
};

/**
 * @brief A light in the scene, placed and turned by the entity's Transform.
 *
 * A spot shines along its forward direction.
 */
struct Light {
    static constexpr float SHADOW_BIAS        = 0.5f;  ///< How far a point is moved toward the light before the compare, in texels of the shadow map. biasSlide in shaders/opengl/include/shadows.glsl adds to it at a grazing angle.
    static constexpr float SHADOW_NORMAL_BIAS = 1.0f;  ///< How far a point is moved along its normal before the compare, in shadow texels, times the sine of the angle between the light and the normal.
    static constexpr float LAMP_HEIGHT        = 2.0f;  ///< In meters: how high above the floor a new lamp or spot hangs, unless a ceiling is too low for it. It lights the floor from there as the default sun does from overhead.

    LightType type      = LightType::Directional;
    glm::vec3 color     = {1.0f, 1.0f, 1.0f};
    float     intensity = 1.0f;

    float radius = 10.0f;

    float innerConeAngle = 0.5f;
    float outerConeAngle = 0.785f;

    LightShadows shadows = LightShadows::Live;

    float shadowDistance = DEFAULT_SHADOW_DISTANCE;

    int shadowPriority = 0;

    float sourceRadius = glm::radians(0.5f);

    float flicker = 0.0f;

    bool inCaptures = true;
};

/**
 * @brief The share of its intensity that a light shines with, as its `flicker` makes it waver.
 *
 * @param light   A steady or a directional one always has 1.
 * @param seconds The time of the world, in seconds.
 * @param slot    The slot of the light's entity, so that two fires do not flicker together.
 * @return The share, from 1 - flicker to 1.
 */
float flickerWave(const Light& light, double seconds, uint32_t slot);

/**
 * @brief The sun of the scene: the directional light with the lowest slot that is not hidden.
 *
 * @param scene The scene to search.
 * @return The entity, or null when there is none.
 */
EntityId findKeyLight(const Scene& scene);

/**
 * @brief Make a light whose strength, reach and source suit its type, and which still shines when its type is changed.
 *
 * @param type The type.
 * @return The light.
 */
Light generateLight(LightType type);

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::LightType, "Directional", "Point", "Spot")
VKM_ENUM_NAMES(::Vkm::Engine::LightShadows, "None", "Live", "Baked")

VKM_REFLECT_BEGIN(::Vkm::Engine::Light)
    VKM_F(type, "A sun, a point lamp or a spot")
    VKM_F(color)
    VKM_F(intensity, 0.0f, 100000.0f, "How bright: the default sun is 3, a room's lamp about 10")
    VKM_F(radius, 0.1f, 1000.0f, "How far a lamp or a spot reaches")
    VKM_F(innerConeAngle, 0.0f, 1.5708f, "A spot's cone at full brightness")
    VKM_F(outerConeAngle, 0.0f, 1.5708f, "A spot's cone where its light ends")
    VKM_F(shadows, "Live, drawn each frame; Baked, for one that never moves: fixed meshes' shadows in it are baked")
    VKM_F(shadowDistance, 1.0f, 1000.0f, "How far from the camera a sun's shadows reach")
    VKM_F(shadowPriority, -100.0f, 100.0f, "When the atlas is full, the highest keep their shadows, then the nearest")
    VKM_F(sourceRadius, 0.0f, 2.0f, "Its source's size: a larger one has a wider highlight and softer baked shadows; the sun is 0.27 deg")
    VKM_F(flicker, 0.0f, 1.0f, "How deep it wavers, as a fire does: 0 steady, 1 to dark")
    VKM_F(inCaptures, "Off for one that never holds still, or nearby probes never settle")
VKM_REFLECT_END()
