#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Reflections and indirect light for the inside of a box, such as a room.
 *
 * The box is centered on the Transform, from where the probe captures the scene.
 */
struct ReflectionProbe {
    glm::vec3 halfExtents = glm::vec3(5.0f);
    float     falloff     = 0.0f;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::ReflectionProbe)
    VKM_F(halfExtents, 0.1f, 1000.0f, "Half its box, which should reach to the middle of the room's walls, floor and ceiling")
    VKM_F(falloff, 0.0f, 1.0f, "The share of the box over which it fades into a larger probe around it, or the sky: 0 in a closed room")
VKM_REFLECT_END()
