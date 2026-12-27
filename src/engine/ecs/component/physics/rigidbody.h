#pragma once

#include <cstdint>
#include <optional>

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

    glm::vec3 surfaceVelocity = {0.0f, 0.0f, 0.0f};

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
    glm::vec3 tickVelocity = {0.0f, 0.0f, 0.0f};        ///< Its linearVelocity as the last tick left it: what it has more as the next begins, the game gave it. Not saved.
    uint8_t   teleports    = 0;                         ///< How many times markTeleport() was called, counting round. It travels, so every end draws the jump as a cut. Not saved.
    bool      couldMove    = false;                     ///< Whether a tick has run the body while it was not Static, so it may no longer stand where its file has it. Not saved.

    std::optional<glm::quat> teleportFacing;  ///< The world rotation it was last put with, by teleport() or NetSession::instantiateShared, which a FollowCamera turns to at a teleport and as it starts to follow the body. None after markTeleport(), and cleared by a game to leave the player's look as it is. It travels. Not saved.

    EntityId  supportBody{};                       ///< In the last tick, the body whose contact normal points up the most, triggers aside. Null when nothing touched it.
    glm::vec3 supportNormal = {0.0f, 1.0f, 0.0f};  ///< The normal of that contact, pointing into this body. World up when nothing touched it.

    glm::vec3 blockNormal = {0.0f, 1.0f, 0.0f};  ///< The most level normal among the contacts, but for a loose body that lies on it: of what blocks its way. World up when nothing does.

    /**
     * @brief Wake a body and count its rest from zero.
     *
     * Setting a velocity wakes a body by itself.
     *
     * @param rb The body.
     */
    static void wake(Rigidbody& rb) {
        rb.sleeping   = false;
        rb.sleepTimer = 0.0f;
    }

    /**
     * @brief Say that the body's next move is a jump.
     *
     * Otherwise a Kinematic body gets a velocity from it and flings away what it touches, and in a networked game every end draws it sliding across. To put a body somewhere, call teleport(), which calls this.
     *
     * @param rb The body.
     */
    static void markTeleport(Rigidbody& rb) {
        rb.tickPosed = false;
        rb.teleportFacing.reset();
        ++rb.teleports;
    }
};

/**
 * @brief A Rigidbody as the physics library describes a body, without its id, parts, pose and surface, which its pose turns.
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
    VKM_F(mass, 0.01f, 100000.0f, "Kilograms, while Dynamic")
    VKM_F(linearDamping, 0.0f, 1.0f, "Speed it bleeds a second")
    VKM_F(angularDamping, 0.0f, 1.0f, "Spin it bleeds a second")
    VKM_F(restitution, 0.0f, 1.0f, "Bounciness")
    VKM_F(friction, 0.0f, 2.0f, "How it grips what it slides on")
    VKM_F(surfaceVelocity, -Vkm::Physics::MAX_SPEED, Vkm::Physics::MAX_SPEED, "How fast its surface runs along itself, in its own axes, as a belt's: it carries what lies on it")
    VKM_F(gravityScale, 0.0f, 3.0f, "Multiplies the world's gravity: 0 floats; a pull past vkmPhysics' MAX_ACCELERATION leaves it out")
    VKM_F(layer, "The layer it is on, one bit; None collides with nothing")
    VKM_F(collidesWith, "A pair collides only if each is in the other's layers")
    VKM_F(freezeRotation, "Contacts never turn it")
    VKM_F(canSleep, "Off for one whose contacts a script must hear of while it rests")
VKM_REFLECT_END()
