#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

#include <glm/glm.hpp>

#include "base/math/damp.h"
#include "base/reflect/reflect.h"
#include "ecs/component/physics/stance.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Moves a character: it turns a wanted direction into velocity on a Rigidbody, and reports what the character stands on.
 *
 * The entity needs an enabled capsule Collider and a Rigidbody. The body never topples and never sleeps, whatever its freezeRotation and canSleep say.
 */
struct CharacterController {
    glm::vec3 moveInput     = {0.0f, 0.0f, 0.0f};  ///< The horizontal velocity wanted, in world space, in m/s.
    bool      jumpRequested = false;               ///< Every simulated tick clears it, whether the character jumped or not.

    float jumpSpeed     = 5.0f;
    float acceleration  = 40.0f;
    float airControl    = 0.25f;
    float maxSlopeAngle = 50.0f;

    bool  canBeShoved = false;
    float coastDrag   = 0.0f;

    float stepHeight    = 0.4f;
    float stepClimbTime = 0.12f;

    bool      climbing    = false;               ///< Holds on to a face, against gravity. Every tick clears it, so set it again for each.
    glm::vec3 climbNormal = {0.0f, 0.0f, 1.0f};  ///< Points out of the climbed face, in world space. Only its level part is used.
    float     climbSpeed  = 3.0f;

    Stance wantedStance = Stance::Standing;  ///< Kept until the game changes it. A stance that is not turned on reads as Standing.

    bool  canCrouch    = true;
    float crouchHeight = 1.0f;

    bool  canGoProne  = false;
    float proneHeight = 0.6f;

    bool  canSlide       = false;
    bool  slideRequested = false;  ///< Every simulated tick clears it, whether the character slid or not. A slide starts crouched on the ground, and coasts.
    float slideSpeed     = 7.0f;

    bool      grounded      = false;               ///< Read-only. On a surface no steeper than maxSlopeAngle.
    float     measuredSpeed = 0.0f;                ///< Read-only, at every end. The horizontal speed it gave the character, a coast's included, in m/s: what a walking clip is paced by. Up a step it is the walk it came with, but at an end that does not simulate it the body's own.
    glm::vec3 walkVelocity  = {0.0f, 0.0f, 0.0f};  ///< Read-only. The velocity it gave its walk, relative to its ground, while it stands there or climbs a step and does not coast; zero otherwise. The physics step runs the body's surface back at it, so the ground's friction rubs only the rest. Stored, as the step that stops the body at a riser leaves its velocity without the walk that the climb goes on with.

    bool  jumping   = false;                                 ///< Read-only. Thrown off the ground and still rising. Never grounded meanwhile.
    bool  airborne  = false;                                 ///< Read-only, at every end. In the air for good: thrown, or fallen farther than a step that it could climb, until it stands or holds on again. A lower drop is walked, down as up.
    float fallFromY = std::numeric_limits<float>::lowest();  ///< Read-only. The highest its feet have been since it last stood or held on, as a world Y.

    // Mounting a step takes several ticks and lifts the character off the ground, so these carry it to the height measured at its start.
    bool      stepping     = false;               ///< Read-only.
    float     stepTargetY  = 0.0f;                ///< Read-only. The height the feet climb to, as a world Y.
    glm::vec3 stepPush     = {0.0f, 0.0f, 0.0f};  ///< Read-only. The level velocity toward the step below its top, set as a climb begins: what carries the foot radius * (1 - sin(maxSlopeAngle)) past the edge in the climb's time, and never faster than the walk. A nudge, not a leap.
    glm::vec3 stepVelocity = {0.0f, 0.0f, 0.0f};  ///< Read-only. The level velocity that the climb came with, which comes back on the step's top.
    glm::vec3 groundNormal = {0.0f, 1.0f, 0.0f};  ///< Read-only. World up in the air.

    EntityId  groundEntity;                         ///< Read-only. What it stands on while grounded, at every end, and the step while it climbs one, which carries it. Null otherwise.
    glm::vec3 groundVelocity = {0.0f, 0.0f, 0.0f};  ///< Read-only, at every end. The velocity of what it stands on at its feet, in m/s. Steering is relative to it.
    float     groundSpin     = 0.0f;                ///< Read-only, at every end. How fast what it stands on turns about world up, in rad/s.

    Stance stance             = Stance::Standing;  ///< Read-only. As wanted, or lower while a ceiling leaves no room to rise.
    float  standingHalfHeight = 0.0f;              ///< Read-only. The capsule's halfHeight from before it got short. 0 while the character stands.

    /// How a view that it carries glides over an edge, a step and a landing, which move the character at once.
    struct Glide {
        Math::Settling<glm::vec3> left;                        ///< How far the view is from the character, in the world. It settles with every tick (glideAfter).
        std::optional<glm::vec3>  headedTo;                    ///< Where the last tick sent the character, in the world.
        glm::vec3                 heave = {0.0f, 0.0f, 0.0f};  ///< Its vertical velocity then, and in a climb how far the climb holds back its level walk too. The view glides over a change of it.
    };
    Glide glide;  ///< Read-only.

    glm::vec3 coastVelocity = {0.0f, 0.0f, 0.0f};  ///< Read-only. The level velocity, relative to its ground, that a shove or a slide left it and nobody steers: moveInput only turns it, and the ground's grip and coastDrag slow it until steering is as fast. Zero while it is steered.

    /**
     * @brief Forget its ground, its speed and what it was asked to do next.
     *
     * Its settings, its stance and its moveInput stay.
     *
     * @param cc The controller.
     */
    static void stop(CharacterController& cc);

    /// What is left of its view's glide @p seconds after its last tick: a FollowCamera stands that far off it.
    Math::Settling<glm::vec3> glideAfter(float seconds) const {
        if (stepClimbTime <= 0.0f) return {};
        Math::Settling<glm::vec3> after = Math::settled(glide.left, Math::TENTH_LEFT / stepClimbTime, seconds);
        // Farther off than a step it would be in what the character stands on.
        const float size = glm::length(after.gap);
        if (size > stepHeight) after.gap *= stepHeight / size;
        return after;
    }

    bool coasting() const { return coastVelocity != glm::vec3(0.0f); }

    /// The least upward part that the normal of a surface it can walk on has: cos(maxSlopeAngle).
    float slopeLimit() const { return std::cos(glm::radians(glm::clamp(maxSlopeAngle, 0.0f, 90.0f))); }

    /// The walkVelocity that a tick leaves with the body moving at @p velocity.
    glm::vec3 walkOf(const glm::vec3& velocity) const {
        return grounded && !coasting() ? velocity - groundVelocity : glm::vec3(0.0f);
    }

    /// Coasting crouched on its ground, with canSlide on.
    bool sliding() const {
        return coasting() && stance == Stance::Crouched && (grounded || stepping) && canSlide;
    }
};

} // namespace Vkm::Engine

// Only the settings are saved. The other fields change every tick.
VKM_REFLECT_BEGIN(::Vkm::Engine::CharacterController)
    VKM_F(jumpSpeed, 0.0f, 100.0f, "Upward speed a jump starts at")
    VKM_F(acceleration, 0.0f, 1000.0f, "How fast its velocity closes on the direction asked for")
    VKM_F(airControl, 0.0f, 1.0f, "The share of that acceleration it has in the air")
    VKM_F(maxSlopeAngle, 0.0f, 90.0f, "Steeper than this, in degrees, holds nothing up: it slides")
    VKM_F(canBeShoved, "Coasts on a push nobody steered, such as a blast's; off, steering takes it back at once")
    VKM_F(coastDrag, 0.0f, 1000.0f, "How fast a shove's or a slide's speed fades, besides the ground's grip")
    VKM_F(stepHeight, 0.0f, 10.0f, "Tallest thing it climbs instead of stopping; 0 makes a curb a wall")
    VKM_F(stepClimbTime, 0.0f, 10.0f, "Seconds a climb of the full step height takes; 0 climbs in one tick")
    VKM_F(climbSpeed, 0.0f, 100.0f, "Up or down a face while gameplay holds it to one")
    VKM_F(canCrouch, "Crouches when asked; off, asking does nothing")
    VKM_F(crouchHeight, 0.1f, 10.0f, "The capsule's whole height crouched, caps included; its feet stay put")
    VKM_F(canGoProne, "Lies prone when asked; off, asking does nothing")
    VKM_F(proneHeight, 0.1f, 10.0f, "The capsule's whole height lying prone, caps included; its feet stay put")
    VKM_F(canSlide, "Slides when asked at a crouch, so only with canCrouch on; off, asking does nothing")
    VKM_F(slideSpeed, 0.0f, 100.0f, "The speed a slide starts at, unless it moves faster already; it coasts from there")
VKM_REFLECT_END()

namespace Vkm::Engine {

// Names what stays, so that state added to the struct is forgotten too.
inline void CharacterController::stop(CharacterController& cc) {
    CharacterController stopped;
    Reflect::copyFields(stopped, cc);
    stopped.moveInput          = cc.moveInput;
    stopped.wantedStance       = cc.wantedStance;
    stopped.stance             = cc.stance;
    stopped.standingHalfHeight = cc.standingHalfHeight;
    cc                         = stopped;
}

} // namespace Vkm::Engine
