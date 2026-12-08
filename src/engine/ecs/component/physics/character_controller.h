#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Moves a character: it turns a wanted direction into velocity on a Rigidbody, and reports what the character stands on. The entity needs an enabled capsule Collider, and a Rigidbody with freezeRotation on and canSleep off.
 */
struct CharacterController {
    glm::vec3 moveInput     = {0.0f, 0.0f, 0.0f};  ///< The horizontal velocity wanted, in world space, in m/s.
    bool      jumpRequested = false;               ///< Every simulated tick clears it, whether the character jumped or not.

    float jumpSpeed     = 5.0f;
    float acceleration  = 40.0f;
    float airControl    = 0.25f;
    float maxSlopeAngle = 50.0f;

    float knockbackDrag = 0.0f;

    float stepHeight    = 0.4f;
    float stepClimbTime = 0.12f;

    bool      climbing    = false;               ///< Holds on to a face, against gravity. Every tick clears it, so set it again for each.
    glm::vec3 climbNormal = {0.0f, 0.0f, 1.0f};  ///< Points out of the climbed face, in world space. Only its level part is used.
    float     climbSpeed  = 3.0f;

    bool  crouching    = false;  ///< Not cleared: set it while the key is down.
    float crouchHeight = 1.0f;

    bool  grounded      = false;  ///< Read-only. On a surface no steeper than maxSlopeAngle.
    float measuredSpeed = 0.0f;   ///< Read-only. The horizontal speed that its steering gave it, in m/s.

    bool jumping = false;  ///< Read-only. Thrown off the ground and still rising. Never grounded meanwhile.

    // Mounting a step takes several ticks and lifts the character off the ground, so these carry it to the height measured at its start.
    bool      stepping     = false;               ///< Read-only.
    float     stepTargetY  = 0.0f;                ///< Read-only. The height the feet climb to, as a world Y.
    float     stepFromY    = 0.0f;                ///< Read-only. The feet's height at the climb's last tick, as a world Y.
    glm::vec3 groundNormal = {0.0f, 1.0f, 0.0f};  ///< Read-only. World up in the air.

    glm::vec3 groundVelocity = {0.0f, 0.0f, 0.0f};  ///< Read-only. The velocity of what it stands on at its feet, in m/s. Steering is relative to it.
    float     groundSpin     = 0.0f;                ///< Read-only. How fast what it stands on turns about world up, in rad/s.

    bool  crouched           = false;  ///< Read-only. The capsule is short, because of `crouching` or a low ceiling.
    float standingHalfHeight = 0.0f;   ///< Read-only. The capsule's halfHeight from before it got short. 0 while the character stands.
};

} // namespace Vkm::Engine

// Only the settings are saved. The other fields change every tick.
VKM_REFLECT_BEGIN(::Vkm::Engine::CharacterController)
    VKM_F(jumpSpeed, 0.0f, 100.0f, "Upward speed a jump starts at")
    VKM_F(acceleration, 0.0f, 1000.0f, "How fast its velocity closes on the direction asked for")
    VKM_F(airControl, 0.0f, 1.0f, "The share of that acceleration it has in the air")
    VKM_F(maxSlopeAngle, 0.0f, 90.0f, "Steeper than this, in degrees, holds nothing up: it slides")
    VKM_F(knockbackDrag, 0.0f, 1000.0f, "How fast a shove's speed bleeds off; 0 leaves it to steering")
    VKM_F(stepHeight, 0.0f, 10.0f, "Tallest thing it climbs instead of stopping; 0 makes a curb a wall")
    VKM_F(stepClimbTime, 0.0f, 10.0f, "Seconds a climb of the full step height takes; 0 climbs in one tick")
    VKM_F(climbSpeed, 0.0f, 100.0f, "Up or down a face while gameplay holds it to one")
    VKM_F(crouchHeight, 0.1f, 10.0f, "The capsule's whole height crouched, caps included; its feet stay put")
VKM_REFLECT_END()
