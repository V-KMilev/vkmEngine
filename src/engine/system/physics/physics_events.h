#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "vkm_log/assert.h"

#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief What a tick found about a contact between two colliders.
 *
 * The events are queued for the next EventBus flush, and a replayed tick sends none.
 */
enum class ContactPhase : uint8_t {
    Began,   ///< The two did not touch in the tick before.
    Stayed,  ///< They still touch. Sent only while one of the two is awake and not static.
    Ended,   ///< They no longer touch, or one of them no longer exists.
};

/**
 * @brief A contact between two bodies, neither of them a trigger.
 *
 * The two push each other, unless a fast one went through a loose one within the tick. Then Ended comes in the next tick, and nothing was pushed.
 *
 * `a` has the lower slot. On Ended, `point`, `normal` and `speed` have their default values, and either entity may no longer exist.
 */
struct CollisionEvent {
    EntityId     a;
    EntityId     b;
    ContactPhase phase  = ContactPhase::Began;
    glm::vec3    point  = {0.0f, 0.0f, 0.0f};  ///< Where the two struck hardest, in world space.
    glm::vec3    normal = {0.0f, 1.0f, 0.0f};  ///< From a to b.
    float        speed  = 0.0f;  ///< How fast the two moved toward each other there along `normal`, before they pushed each other, in m/s.
};

/**
 * @brief A CollisionEvent as one of its two entities sees it.
 *
 * On Ended, only `other` is set.
 */
struct Collision {
    EntityId  other;
    glm::vec3 point  = {0.0f, 0.0f, 0.0f};  ///< Where the two struck hardest, in world space.
    glm::vec3 normal = {0.0f, 0.0f, 0.0f};  ///< From `other` toward this entity.
    float     speed  = 0.0f;                ///< How fast the two moved toward each other there, in m/s.

    /**
     * @brief What @p self sees of @p event.
     *
     * @param event A contact of @p self.
     * @param self  The event's `a` or its `b`.
     * @return The contact, with the normal toward @p self.
     */
    static Collision seenBy(const CollisionEvent& event, EntityId self) {
        VKM_ASSERT(event.a == self || event.b == self, "Collision::seenBy: self is not one of the pair");
        const bool isA = event.a == self;
        Collision hit;
        hit.other = isA ? event.b : event.a;
        if (event.phase == ContactPhase::Ended) return hit;
        hit.point  = event.point;
        hit.normal = isA ? -event.normal : event.normal;
        hit.speed  = event.speed;
        return hit;
    }
};

/**
 * @brief A character came down on ground out of the air (CharacterController::airborne).
 *
 * Queued as the contacts are, at every end of a networked game, also for a character that this end does not simulate. One that is teleported to the ground sends none.
 */
struct LandingEvent {
    EntityId entity;        ///< Has the CharacterController.
    EntityId ground;        ///< What it landed on.
    float    speed = 0.0f;  ///< How fast the two came together, up and down, in m/s: a jump on the spot lands at about its jumpSpeed.
};

/**
 * @brief An entity began to overlap a trigger collider, still overlaps it, or stopped.
 *
 * Each trigger of a pair sends one. A trigger does not notice a static body.
 */
struct TriggerEvent {
    EntityId     trigger;  ///< Has the trigger collider.
    EntityId     other;    ///< May no longer exist on Ended.
    ContactPhase phase = ContactPhase::Began;
};

} // namespace Vkm::Engine
