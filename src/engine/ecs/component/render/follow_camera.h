#pragma once

#include <cstdint>
#include <string>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Makes a camera the player's view: it follows an entity from behind, moving closer when a wall is in the way.
 *
 * FollowCameraSystem writes its Transform, and takes the direction of view from the rotation there, so write that to turn the view. The camera must not have a parent.
 *
 * It looks the way the body that carries its target was put to face (Rigidbody::teleportFacing), once as it starts to follow that body and once at each teleport, which is a cut. Given another body in place of the one it follows, it keeps its look, unless that one was destroyed, as at a respawn as a new character. The pointer turns it at the player's mouse sensitivity, slowed by the camera's zoom (docs/render/using.md, "Cameras").
 */
struct FollowCamera {
    EntityId    target;
    float       distance    = 4.5f;
    float       height      = 1.0f;
    std::string lookAction;
    float       sensitivity = 0.0035f;
    float       minPitch    = glm::radians(-70.0f);
    float       maxPitch    = glm::radians(60.0f);
    float       glide       = 0.0f;

    float     pulledIn   = 0.0f;   ///< How many meters closer than `distance` a wall keeps the camera. Not saved.
    float     pullSpeed  = 0.0f;   ///< How fast pulledIn changes while the camera moves back out, in m/s. Not saved.
    float     blockedFor = 0.0f;   ///< Seconds that something has stood nearer than the camera while the camera stayed out. Not saved.
    bool      following  = false;  ///< Whether it was placed behind its target in the last frame that moved. Not saved.
    float     glideLeft  = 0.0f;   ///< Seconds of the glide still to go. Not saved.
    glm::vec3 glideFrom{0.0f};     ///< Where the camera stood as it started following. Not saved.
    EntityId  carrier;             ///< The body its target was on or below in the last frame that it followed one. Not saved.
    uint8_t   teleports  = 0;      ///< That body's Rigidbody::teleports then. Not saved.
    EntityId  before;              ///< The carrier that it followed before this one, such as the driver of a vehicle. Not saved.
    uint8_t   putBefore  = 0;      ///< The teleports of that one as it left it. Not saved.
    bool      tooNear    = false;  ///< Whether a wall keeps it so near the character it follows that this would fill the view. The frame then leaves that figure out, and not its shadow. Not saved.
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::FollowCamera)
    VKM_F(target, "The entity it follows; none leaves it where it is")
    VKM_F(distance, 0.0f, 100.0f, "How far behind it sits with nothing in the way")
    VKM_F(height, -10.0f, 10.0f, "How high over the target's origin it orbits")
    VKM_F(lookAction, "An action held to orbit it with the pointer, such as Look")
    VKM_F(sensitivity, 0.0f, 0.1f, "Radians it turns for each step the pointer moves")
    VKM_F(minPitch, -1.5533f, 1.5533f, "The lowest it looks")
    VKM_F(maxPitch, -1.5533f, 1.5533f, "The highest it looks")
    VKM_F(glide, 0.0f, 10.0f, "Seconds it takes to move from where it stands to behind its target as it starts following; 0 cuts")
VKM_REFLECT_END()
