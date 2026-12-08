#pragma once

#include <string>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Makes a camera follow an entity from behind, moving closer when a wall is in the way. FollowCameraSystem writes its Transform, and takes the direction of view from the rotation there, so write that to turn the view. The camera must not have a parent.
 */
struct FollowCamera {
    EntityId    target;
    float       distance    = 4.5f;
    float       height      = 1.0f;
    std::string lookAction;
    float       sensitivity = 0.0035f;
    float       minPitch    = glm::radians(-70.0f);
    float       maxPitch    = glm::radians(60.0f);

    float pulledIn = 0.0f;  ///< How many meters closer than `distance` a wall keeps the camera. Not saved.
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::FollowCamera)
    VKM_F(target, "The entity it follows; none leaves it where it is")
    VKM_F(distance, 0.0f, 100.0f, "How far behind it sits with nothing in the way")
    VKM_F(height, -10.0f, 10.0f, "How high over the target's origin it orbits")
    VKM_F(lookAction, "An action held to orbit it with the pointer, such as Look")
    VKM_F(sensitivity, 0.0f, 0.1f, "Radians it turns a pixel the pointer moves")
    VKM_F(minPitch, -1.5533f, 1.5533f, "The lowest it looks")
    VKM_F(maxPitch, -1.5533f, 1.5533f, "The highest it looks")
VKM_REFLECT_END()
