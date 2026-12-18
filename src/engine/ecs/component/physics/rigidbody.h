#pragma once

#include <cstdint>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/body.h"

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Makes an entity a body that the physics moves: how it moves, its material and its mass.
 */
struct Rigidbody {
    glm::vec3 linearVelocity  = {0.0f, 0.0f, 0.0f};
    glm::vec3 angularVelocity = {0.0f, 0.0f, 0.0f};

    Physics::Motion motion = Physics::Motion::Dynamic;

    float mass = 1.0f;

    float linearDamping  = 0.01f;
    float angularDamping = 0.05f;

    float restitution = 0.2f;
    float friction    = 0.5f;

    float gravityScale = 1.0f;

    int layer = 1;

    int collidesWith = ~0;

    bool freezeRotation = false;
    bool canSleep       = true;
    bool sleeping       = false;  ///< As the last tick left it.

    float sleepTimer = 0.0f;  ///< How long the body has been at rest, in seconds. Not saved.

    bool held = true;  ///< Whether a contact or a joint held the body in the last tick. True before the first tick. Not saved.

    glm::vec3 tickPosition = {0.0f, 0.0f, 0.0f};        ///< Where the last live tick left the body, in world space. A Kinematic body's velocity is measured from here. Not saved.
    glm::quat tickRotation = {1.0f, 0.0f, 0.0f, 0.0f};  ///< The rotation there.
    bool      tickPosed    = false;                     ///< Whether the two hold a pose. False before the first tick and after markTeleport().

    EntityId  supportBody{};                       ///< In the last tick, the body whose contact normal points up the most, triggers aside. Null when nothing touched it.
    glm::vec3 supportNormal = {0.0f, 1.0f, 0.0f};  ///< The normal of that contact, pointing into this body. World up when nothing touched it.

    glm::vec3 blockNormal = {0.0f, 1.0f, 0.0f};  ///< The most level normal among the contacts, which is of what blocks its way. World up when nothing touched it.

    /**
     * @brief Wake a body and count its rest from zero. Setting a velocity wakes a body by itself.
     *
     * @param rb The body.
     */
    static void wake(Rigidbody& rb) {
        rb.sleeping   = false;
        rb.sleepTimer = 0.0f;
    }

    /**
     * @brief Say that the body's next move is a jump. Otherwise a Kinematic body gets a velocity from it and flings away what it touches.
     *
     * @param rb The body.
     */
    static void markTeleport(Rigidbody& rb) { rb.tickPosed = false; }
};

/**
 * @brief A Rigidbody as the physics library describes a body, without its id, parts and pose.
 *
 * @param rb The component.
 * @return The body. Its other fields have their defaults.
 */
inline Physics::Body physicsBodyOf(const Rigidbody& rb) {
    Physics::Body body;
    body.motion          = rb.motion;
    body.mass            = rb.mass;
    body.linearDamping   = rb.linearDamping;
    body.angularDamping  = rb.angularDamping;
    body.restitution     = rb.restitution;
    body.friction        = rb.friction;
    body.gravityScale    = rb.gravityScale;
    body.layer           = rb.layer;
    body.collidesWith    = rb.collidesWith;
    body.freezeRotation  = rb.freezeRotation;
    body.canSleep        = rb.canSleep;
    body.linearVelocity  = rb.linearVelocity;
    body.angularVelocity = rb.angularVelocity;
    body.sleeping        = rb.sleeping;
    body.sleepTimer      = rb.sleepTimer;
    body.held            = rb.held;
    return body;
}

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Physics::Motion, "Dynamic", "Kinematic", "Static")

VKM_REFLECT_BEGIN(::Vkm::Engine::Rigidbody)
    VKM_F(linearVelocity, "World velocity of its origin; a Kinematic body's is measured from how it moved")
    VKM_F(angularVelocity, "World spin about its origin: its axis times its speed")
    VKM_F(motion, "Dynamic falls and is pushed, Kinematic is moved, Static never moves")
    VKM_F(mass, 0.01f, 1000.0f, "Kilograms, while Dynamic")
    VKM_F(linearDamping, 0.0f, 1.0f, "Speed it bleeds a second")
    VKM_F(angularDamping, 0.0f, 1.0f, "Spin it bleeds a second")
    VKM_F(restitution, 0.0f, 1.0f, "Bounciness")
    VKM_F(friction, 0.0f, 2.0f, "How it grips what it slides on")
    VKM_F(gravityScale, 0.0f, 2.0f, "Multiplies the world's gravity: 0 floats; a pull past vkmPhysics' MAX_ACCELERATION leaves it out")
    VKM_F(layer, "The layer it is on, one bit; None collides with nothing")
    VKM_F(collidesWith, "A pair collides only if each is in the other's layers")
    VKM_F(freezeRotation, "Contacts never turn it: for a character")
    VKM_F(canSleep, "Off for one a script drives that must answer at rest")
VKM_REFLECT_END()
