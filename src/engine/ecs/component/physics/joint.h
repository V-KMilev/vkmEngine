#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/joint.h"

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Ties this entity's body to another one, at a point on each.
 *
 * Without a Rigidbody, the `connected` entity holds this body to its place in the world.
 */
struct Joint {
    Physics::JointType type = Physics::JointType::Point;

    EntityId  connected{};
    glm::vec3 anchor          = {0.0f, 0.0f, 0.0f};
    glm::vec3 connectedAnchor = {0.0f, 0.0f, 0.0f};

    float distance = -1.0f;

    float resolvedDistance = -1.0f;  ///< The length that the joint holds. Negative until its first step sets it. Not saved.

    float stiffness = 1.0f;

    float holdTorque = 0.0f;

    float holdHertz = Physics::Joint{}.holdHertz;

    glm::quat heldRotation = {1.0f, 0.0f, 0.0f, 0.0f};  ///< The rotation of the connected body in the frame of this one, which holdTorque holds. Not saved.

    bool heldResolved = false;  ///< Whether heldRotation is set. Cleared while this end steps neither body. Not saved.

    bool  collideConnected = false;
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Physics::JointType, "Point", "Distance")

VKM_REFLECT_BEGIN(::Vkm::Engine::Joint)
    VKM_F(type, "Point holds the anchors together, Distance a length apart")
    VKM_F(connected, "The body it is tied to; none, or itself, turns it off")
    VKM_F(anchor, "On this body, in its frame")
    VKM_F(connectedAnchor, "On the other body, in its frame")
    VKM_F(distance, -1.0f, 1000.0f, "Held apart by this; negative takes it from the first tick")
    VKM_F(stiffness, 0.0f, 1.0f, "How hard drifted anchors are pulled back, 0 to 1: at 0 drift is left")
    VKM_F(holdTorque, 0.0f, 10000.0f, "Most torque spent holding their angle; 0 leaves it free")
    VKM_F(holdHertz, "How fast that torque brings the angle back, in hertz, above zero: a stiffer hold sags less under a load")
    VKM_F(collideConnected, "Whether the two still collide: off, as jointed bodies overlap at the joint and would fight")
VKM_REFLECT_END()
