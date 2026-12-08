#define VKM_LOG_CATEGORY "PHYSICS"

#include "system/physics/character_controller_system.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "vkm_log/logger.h"

#include "vkm_physics/body.h"
#include "vkm_physics/part.h"
#include "vkm_physics/tolerance.h"

#include "core/clock.h"
#include "base/profiler.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "net/net_session.h"
#include "base/math/axes.h"
#include "ecs/scene.h"
#include "core/frame/body_pose.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

namespace {

constexpr float CLIMB_SIDE_SHARE = 0.5f;  ///< The share of moveInput's speed along a climbed face that is kept.
constexpr float CLIMB_LEAP_SHARE = 0.5f;  ///< A leap off a face goes away from it at this share of jumpSpeed.

// A character that was Grounded stays so over a crest or down a slope, as long as findGround() finds ground.
enum class Footing : uint8_t {
    Airborne,  ///< Nothing to walk on below it.
    Grounded,  ///< On ground that it can walk on.
    Thrown,    ///< Rising from a jump, a leap off a face, a pad or a blast, until gravity turns it. Never grounded.
    Stepping,  ///< Climbing a step up to stepTargetY. Grounded or not by what it touches.
    Climbing,  ///< Held to a face by gameplay, for this tick only.
};

// Thrown comes first, because a throw ends the climb of a step.
Footing footingOf(const CharacterController& cc) {
    if (cc.jumping) return Footing::Thrown;
    if (cc.stepping) return Footing::Stepping;
    return cc.grounded ? Footing::Grounded : Footing::Airborne;
}

struct Capsule {
    float     radius     = 0.0f;
    float     halfHeight = 0.0f;  ///< Half the length of its straight part.
    glm::vec3 center{0.0f};       ///< In the body's own space.
};

std::optional<Capsule> capsuleOf(const Collider& collider) {
    for (const ColliderPart& part : collider.parts) {
        if (part.shape == ColliderShape::Capsule) return Capsule{part.radius, part.halfHeight, part.center};
    }
    return std::nullopt;
}

struct Probe {
    Scene&      scene;
    QueryFilter filter;             ///< What the body collides with, without itself and its ragdoll.
    glm::vec3   feet{0.0f};         ///< The capsule's lowest point, in world space.
    float       radius     = 0.0f;  ///< The capsule's. The probes are Physics::MAX_SINK narrower, so that they do not meet what it rests against.
    float       slopeLimit = 0.0f;  ///< cos(maxSlopeAngle). A surface whose normal has at least this upward part can be walked on.
};

QueryFilter bodyFilter(EntityId self, const Rigidbody& rb) {
    QueryFilter filter;
    filter.ignore      = self;
    filter.layerMask   = rb.collidesWith;
    filter.casterLayer = rb.layer;
    return filter;
}

std::optional<float> findStep(const Probe& probe, const glm::vec3& direction, float stepHeight) {
    const float probeRadius = probe.radius - Physics::MAX_SINK;
    const float across      = probe.radius * 2.0f;

    // The center of a sphere that just clears the highest step.
    const glm::vec3 mouth = probe.feet + Math::WORLD_UP * (stepHeight + probe.radius);

    if (spherecast(probe.scene, mouth, probeRadius, direction, across, probe.filter)) return std::nullopt;

    const glm::vec3 above = mouth + direction * across;
    const glm::vec3 down  = -Math::WORLD_UP;
    const float drop = stepHeight + probe.radius;
    const std::optional<RayHit> landing = spherecast(
        probe.scene,
        above,
        probeRadius,
        down,
        drop,
        probe.filter
    );
    if (!landing || glm::dot(landing->normal, Math::WORLD_UP) < probe.slopeLimit) return std::nullopt;

    // The feet rest a little inside the ground they stand on.
    const float rise = landing->point.y - probe.feet.y;
    if (rise > Physics::MAX_SINK && rise <= stepHeight + Physics::MAX_SINK) return rise;
    return std::nullopt;
}

bool roomToStand(const Probe& probe, float halfHeight, float standing) {
    const glm::vec3 top = probe.feet + Math::WORLD_UP * (probe.radius + 2.0f * halfHeight);
    const float rise    = 2.0f * (standing - halfHeight);
    return !spherecast(probe.scene, top, probe.radius - Physics::MAX_SINK, Math::WORLD_UP, rise, probe.filter);
}

struct Ground {
    EntityId  entity;
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    float     gap = 0.0f;                ///< From the capsule, along the ground's normal.
};

std::optional<Ground> findGround(const Probe& probe, float depth) {
    if (depth <= 0.0f) return std::nullopt;
    const glm::vec3 center = probe.feet + Math::WORLD_UP * probe.radius;
    const glm::vec3 down   = -Math::WORLD_UP;
    const float sweep = depth + probe.radius;
    const std::optional<RayHit> met = spherecast(
        probe.scene,
        center,
        probe.radius - Physics::MAX_SINK,
        down,
        sweep,
        probe.filter
    );
    if (!met) return std::nullopt;

    const float upright = glm::dot(met->normal, Math::WORLD_UP);
    if (upright < probe.slopeLimit) return std::nullopt;
    // A narrower sphere reaches a slope later than the capsule would.
    const float along = met->distance * upright - Physics::MAX_SINK;
    if (along > depth * upright) return std::nullopt;
    return Ground{met->entity, met->normal, glm::max(along, 0.0f)};
}

struct Carry {
    glm::vec3 velocity{0.0f};  ///< Of the point under the feet, in m/s.
    float     spin = 0.0f;     ///< How fast it turns about the up axis, in rad/s.
};

// As the contact solver computes it.
Carry carriedBy(Scene& scene, EntityId under, const glm::vec3& feet) {
    const Rigidbody* body  = scene.tryGet<Rigidbody>(under);
    const Transform* local = scene.tryGet<Transform>(under);
    if (!body || !local || body->motion == Physics::Motion::Static) return {};

    // Both velocities are of the body's origin.
    const BodyPose  pose  = worldPoseOf(scene, under, *local);
    const glm::vec3 lever = feet - pose.position;
    Carry carry;
    carry.velocity = body->linearVelocity + glm::cross(body->angularVelocity, lever);
    carry.spin     = glm::dot(body->angularVelocity, Math::WORLD_UP);
    return carry;
}

// Only the wall's horizontal direction counts, or it would act as a ramp. Without a contact, the normal is world up, which can be walked on.
glm::vec3 deflectAlongBlock(const glm::vec3& target, const glm::vec3& blockNormal, float slopeLimit) {
    if (glm::dot(blockNormal, Math::WORLD_UP) >= slopeLimit) return target;

    // A ceiling has no horizontal direction to slide along.
    const glm::vec3 axis = Math::leveled(blockNormal);
    if (axis == glm::vec3(0.0f)) return target;
    return target - axis * glm::min(0.0f, glm::dot(target, axis));
}

struct ClimbTarget {
    glm::vec3 velocity{0.0f};  ///< Input toward the face climbs, and away from it descends.
    glm::vec3 out{0.0f};       ///< The horizontal direction away from the face, of length 1.
};

ClimbTarget climbTarget(const glm::vec3& flatInput, const glm::vec3& climbNormal, float climbSpeed) {
    glm::vec3 out = Math::leveled(climbNormal);
    if (out == glm::vec3(0.0f)) out = glm::vec3(0.0f, 0.0f, 1.0f);
    const float into = -glm::dot(flatInput, out);
    const glm::vec3 along = flatInput + out * into;
    return {Math::WORLD_UP * glm::clamp(into, -climbSpeed, climbSpeed) + along * CLIMB_SIDE_SHARE, out};
}

void fitCapsule(CharacterController& cc, Collider& collider) {
    for (ColliderPart& part : collider.parts) {
        if (part.shape != ColliderShape::Capsule) continue;
        const bool isShort = cc.standingHalfHeight > 0.0f;
        if (cc.crouched && !isShort && part.halfHeight > 0.0f) {
            const float low = glm::clamp(cc.crouchHeight * 0.5f - part.radius, 0.0f, part.halfHeight);
            cc.standingHalfHeight = part.halfHeight;
            part.center.y        -= part.halfHeight - low;
            part.halfHeight = low;
        } else if (!cc.crouched && isShort) {
            part.center.y         += cc.standingHalfHeight - part.halfHeight;
            part.halfHeight        = cc.standingHalfHeight;
            cc.standingHalfHeight  = 0.0f;
        }
        return;
    }
}

struct Body {
    Probe probe;               ///< The feet and the radius are only valid when `probed` is true.
    float halfHeight = 0.0f;   ///< Half the length of the capsule's straight part.
    bool  capsule    = false;  ///< Whether it has an enabled capsule collider.
    bool  probed     = false;  ///< Whether steps, ground and headroom can be looked for.
};

// The server may have set `crouched` in a snapshot.
Body measureBody(Scene& scene, EntityId id, CharacterController& cc, const Rigidbody& rb, Collider* shape) {
    if (shape) fitCapsule(cc, *shape);

    const float slopeLimit = std::cos(glm::radians(glm::clamp(cc.maxSlopeAngle, 0.0f, 90.0f)));
    const std::optional<Capsule> capsule = shape && shape->enabled ? capsuleOf(*shape) : std::nullopt;
    const Transform* local = scene.tryGet<Transform>(id);

    const float radius = capsule ? capsule->radius : 0.0f;
    Body body{Probe{scene, bodyFilter(id, rb), glm::vec3(0.0f), radius, slopeLimit}};
    body.halfHeight = capsule ? capsule->halfHeight : 0.0f;
    body.capsule    = capsule.has_value();
    body.probed     = capsule && local && capsule->radius > 0.0f;
    if (body.probed) {
        // In world space, like stepTargetY. The Transform of a character under a parent is not.
        const BodyPose pose = worldPoseOf(scene, id, *local);
        body.probe.feet = pose.position + pose.rotation * capsule->center
            - Math::WORLD_UP * (capsule->halfHeight + capsule->radius);
    }
    return body;
}

void updateCrouch(CharacterController& cc, const Body& body, Collider* shape) {
    if (cc.crouching) {
        cc.crouched = true;
    } else if (cc.crouched) {
        const float standing = cc.standingHalfHeight;
        const bool sized     = body.probed && standing > 0.0f;
        cc.crouched = sized && !roomToStand(body.probe, body.halfHeight, standing);
    }
    if (shape) fitCapsule(cc, *shape);
}

struct Stride {
    Footing   from     = Footing::Airborne;  ///< As the last tick left it.
    Footing   footing  = Footing::Airborne;  ///< As this tick finds it.
    bool      grounded = false;              ///< Whether it is on ground that it can walk on.
    glm::vec3 flatInput{0.0f};               ///< moveInput without its vertical part.
    glm::vec3 lastCarry{0.0f};               ///< The velocity of the ground that carried it in the last tick.
    float     dt       = 0.0f;               ///< The tick's length in seconds.

    std::optional<float> snapGap;  ///< How far below its feet the ground is that it is kept on. No value when it touches its ground or has none.
};

float leavingSpeed(
    const CharacterController& cc,
    const Rigidbody& rb,
    bool touching,
    const glm::vec3& carry,
    float slopeLimit
) {
    const glm::vec3 overNow = rb.linearVelocity - carry;
    float leaving = touching ? glm::dot(overNow, rb.supportNormal) : rb.linearVelocity.y;
    if (touching && glm::dot(rb.blockNormal, Math::WORLD_UP) >= slopeLimit) {
        leaving = glm::min(leaving, glm::dot(overNow, rb.blockNormal));
    }
    if (cc.grounded) {
        const float offLast = glm::dot(rb.linearVelocity - cc.groundVelocity, cc.groundNormal);
        leaving = touching ? glm::min(leaving, offLast) : offLast;
    }
    return leaving;
}

bool isThrown(const Scene& scene, const Rigidbody& rb, Footing from, float leaving, float dt) {
    if (from == Footing::Thrown) {
        const float gravityTick = glm::max(-glm::dot(scene.physics().gravity, Math::WORLD_UP), 0.0f)
            * rb.gravityScale * dt;
        return leaving > gravityTick;
    }
    // A grounded character is thrown when it leaves faster than the speed from which vkmPhysics lets a contact bounce.
    return from == Footing::Grounded && leaving > Physics::RESTITUTION_THRESHOLD;
}

std::optional<Ground> groundToSnapTo(
    const CharacterController& cc,
    const Rigidbody& rb,
    const Body& body,
    float dt
) {
    const glm::vec3 overLast = rb.linearVelocity - cc.groundVelocity;
    const float slopeLimit = body.probe.slopeLimit;
    const float across     = glm::length(glm::vec2(overLast.x, overLast.z));
    const float slope      = std::sqrt(glm::max(1.0f - slopeLimit * slopeLimit, 0.0f));
    const float fall       = 2.0f * across * dt * slope / glm::max(slopeLimit, glm::epsilon<float>());
    // After a hard landing the solver lifts a body out of the ground, at most this fast.
    const float lifted = Physics::MAX_RECOVERY_SPEED * dt;
    return findGround(body.probe, glm::min(glm::max(fall, lifted), cc.stepHeight));
}

Footing footingNow(const CharacterController& cc, const Stride& stride, bool thrown) {
    if (cc.climbing) return Footing::Climbing;
    if (thrown) return Footing::Thrown;
    if (stride.from == Footing::Stepping) return Footing::Stepping;
    return stride.grounded ? Footing::Grounded : Footing::Airborne;
}

Stride standOn(Scene& scene, CharacterController& cc, const Rigidbody& rb, const Body& body, float dt) {
    Stride stride;
    stride.from      = footingOf(cc);
    stride.flatInput = {cc.moveInput.x, 0.0f, cc.moveInput.z};
    stride.lastCarry = cc.groundVelocity;
    stride.dt        = dt;

    const float upright  = glm::dot(rb.supportNormal, Math::WORLD_UP);
    const bool  touching = rb.supportBody && upright >= body.probe.slopeLimit;

    // Steering is relative to the ground, so its velocity is taken off here and added again afterwards.
    Carry carry;
    if (touching && body.probed) carry = carriedBy(scene, rb.supportBody, body.probe.feet);
    const float leaving = leavingSpeed(cc, rb, touching, carry.velocity, body.probe.slopeLimit);
    const bool  thrown  = isThrown(scene, rb, stride.from, leaving, stride.dt);

    stride.grounded = touching && !thrown;
    stride.footing  = footingNow(cc, stride, thrown);
    cc.groundNormal = stride.grounded ? rb.supportNormal : Math::WORLD_UP;
    // It stays grounded when there is ground close below.
    if (stride.from == Footing::Grounded && stride.footing == Footing::Airborne && body.probed) {
        if (const std::optional<Ground> ground = groundToSnapTo(cc, rb, body, stride.dt)) {
            stride.footing  = Footing::Grounded;
            stride.grounded = true;
            stride.snapGap  = ground->gap;
            cc.groundNormal = ground->normal;
            carry           = carriedBy(scene, ground->entity, body.probe.feet);
        }
    }
    cc.groundVelocity = stride.grounded ? carry.velocity : glm::vec3(0.0f);
    cc.groundSpin     = stride.grounded ? carry.spin : 0.0f;
    return stride;
}

// No gravity acts on a character that is held to a face, so this is the velocity it climbs with.
void steerClimb(CharacterController& cc, Rigidbody& rb, Stride& stride) {
    const ClimbTarget climb = climbTarget(stride.flatInput, cc.climbNormal, cc.climbSpeed);
    glm::vec3 velocity = rb.linearVelocity;
    const glm::vec3 delta = climb.velocity - velocity;
    const float distance = glm::length(delta);
    const float step     = cc.acceleration * stride.dt;
    velocity += distance > step ? delta * (step / distance) : delta;
    if (cc.jumpRequested) {
        velocity       = Math::WORLD_UP * cc.jumpSpeed + climb.out * (CLIMB_LEAP_SHARE * cc.jumpSpeed);
        stride.footing = Footing::Thrown;
    }
    cc.climbing       = false;
    cc.jumpRequested  = false;
    cc.measuredSpeed  = glm::length(glm::vec3(velocity.x, 0.0f, velocity.z));
    rb.linearVelocity = velocity;
}

// The rise itself ends the contact with the step, and the climb goes on.
void updateStep(CharacterController& cc, const Rigidbody& rb, const Body& body, Stride& stride) {
    const float inputLenSq = glm::dot(stride.flatInput, stride.flatInput);
    const bool asking = inputLenSq > 0.0f;

    if (stride.footing == Footing::Stepping) {
        const float top     = cc.stepTargetY - Physics::MAX_SINK;
        const bool  arrived = body.probed && body.probe.feet.y >= top;
        const bool  stalled = body.probed && body.probe.feet.y <= cc.stepFromY;
        if (!body.probed || !asking || arrived || stalled) {
            stride.footing = stride.grounded ? Footing::Grounded : Footing::Airborne;
        }
        cc.stepFromY = body.probe.feet.y;
    }

    const bool pushing  = asking && glm::dot(rb.blockNormal, Math::WORLD_UP) < body.probe.slopeLimit;
    const bool mounting = body.probed && cc.stepHeight > 0.0f;
    if (stride.footing != Footing::Grounded || !pushing || !mounting) return;

    const glm::vec3 forward = stride.flatInput / std::sqrt(inputLenSq);
    const std::optional<float> rise = findStep(body.probe, forward, cc.stepHeight);
    if (!rise) return;
    stride.footing = Footing::Stepping;
    cc.stepFromY   = body.probe.feet.y;
    cc.stepTargetY = body.probe.feet.y + *rise;
}

// Limited, so that the first tick does not lift the character all the way.
float stepClimbSpeed(const CharacterController& cc, const Body& body, const Stride& stride) {
    const float remaining = body.probed ? cc.stepTargetY - body.probe.feet.y : 0.0f;
    if (stride.footing != Footing::Stepping || stride.dt <= 0.0f || remaining <= 0.0f) return 0.0f;
    return glm::min(remaining / stride.dt, cc.stepHeight / cc.stepClimbTime);
}

// Horizontal speed above what is asked for and what steering left comes from a shove, and slows down at knockbackDrag. Returns the walking speed while there is a shove.
std::optional<float> steerToward(
    CharacterController& cc,
    const Stride& stride,
    const glm::vec3& target,
    glm::vec3& velocity
) {
    // A fixed step and no easing, so that `acceleration` is in m/s^2 at every speed.
    float rate = cc.acceleration * (stride.grounded ? 1.0f : glm::max(cc.airControl, 0.0f));

    const glm::vec3 flatVelocity = {velocity.x, 0.0f, velocity.z};
    const float speed  = glm::length(flatVelocity);
    const float wanted = glm::length(glm::vec3(target.x, 0.0f, target.z));
    // A change of the ground that carries it, as at a landing on a moving deck, is no shove.
    const glm::vec3 carryChange = cc.groundVelocity - stride.lastCarry;
    const float newCarry = glm::length(glm::vec2(carryChange.x, carryChange.z));
    const float walk     = glm::max(wanted, cc.measuredSpeed + newCarry);
    const float carried  = speed - walk;
    // A speed that moves the body less than the tolerance in a tick counts as none.
    const float unseen = Physics::CONTACT_TOLERANCE / stride.dt;
    const bool  shoved = cc.knockbackDrag > 0.0f && carried > unseen;
    if (shoved) {
        velocity -= flatVelocity * (glm::min(carried, cc.knockbackDrag * stride.dt) / speed);
        rate = cc.acceleration * glm::max(cc.airControl, 0.0f);
    }
    const glm::vec3 delta = target - velocity;
    const float distance = glm::length(delta);
    const float step     = rate * stride.dt;
    const bool tiny    = distance <= unseen;
    const bool clamped = distance > step && !tiny;
    velocity += clamped ? delta * (step / distance) : delta;
    if (!shoved) return std::nullopt;
    return walk;
}

glm::vec3 steerWalk(CharacterController& cc, const Rigidbody& rb, const Body& body, const Stride& stride) {
    const bool stepping = stride.footing == Footing::Stepping;
    glm::vec3 velocity  = rb.linearVelocity - cc.groundVelocity;
    // Before the slope is applied, so that the slope follows the final direction.
    glm::vec3 target = stride.flatInput;
    if (!stepping) target = deflectAlongBlock(target, rb.blockNormal, body.probe.slopeLimit);

    // Off the ground, only gravity changes the vertical speed.
    if (stride.grounded) {
        target -= cc.groundNormal * glm::dot(target, cc.groundNormal);
    } else {
        target.y = velocity.y;
    }
    const std::optional<float> shovedWalk = steerToward(cc, stride, target, velocity);

    // Keep a grounded character on its ground: remove the velocity that would lift it off, and close a gap within this tick.
    if (stride.footing == Footing::Grounded) {
        const float off  = glm::dot(velocity, cc.groundNormal);
        const float kept = stride.snapGap ? -*stride.snapGap / stride.dt : glm::min(off, 0.0f);
        velocity += cc.groundNormal * (kept - off);
    }

    // Set directly. By acceleration, it would be too slow when the character leaves its ground.
    if (stepping) velocity.y = stepClimbSpeed(cc, body, stride);

    // Otherwise the climb's last speed would carry the character on upward like a jump.
    if (stride.from == Footing::Stepping && !stepping) velocity.y = glm::min(velocity.y, 0.0f);

    // Without what remains of a shove.
    const float left = glm::length(glm::vec3(velocity.x, 0.0f, velocity.z));
    cc.measuredSpeed = shovedWalk ? glm::min(left, *shovedWalk) : left;
    return velocity;
}

// Thrown at once, because the contact with the ground is still there in the next tick. The request is always cleared, or a held button would jump again at the next landing.
void jumpIfRequested(CharacterController& cc, Stride& stride, glm::vec3& velocity) {
    if (!cc.jumpRequested) return;
    if (stride.grounded) {
        velocity.y      = cc.jumpSpeed;
        stride.footing  = Footing::Thrown;
        stride.grounded = false;
    }
    cc.jumpRequested = false;
}

void publish(CharacterController& cc, const Stride& stride) {
    cc.grounded = stride.grounded;
    cc.jumping  = stride.footing == Footing::Thrown;
    cc.stepping = stride.footing == Footing::Stepping;
}

// A jump pressed meanwhile must not happen once the character moves again.
void stopSteering(CharacterController& cc) {
    cc.grounded       = false;
    cc.groundNormal   = Math::WORLD_UP;
    cc.groundVelocity = glm::vec3(0.0f);
    cc.groundSpin     = 0.0f;
    cc.stepping       = false;
    cc.jumping        = false;
    cc.climbing       = false;
    cc.jumpRequested  = false;
    cc.measuredSpeed  = 0.0f;
}

} // namespace

void CharacterControllerSystem::fixedUpdate(FrameContext& ctx) {
    PROFILE_SCOPE("CharacterControllerSystem");

    // By entity slot, because one character reads what another wrote in this tick, and the order must not depend on the storage's history.
    Scene& scene = ctx.scene;
    m_order.clear();
    scene.forEach<CharacterController, Rigidbody>(
        [&](EntityId id, CharacterController&, Rigidbody&) { m_order.push_back(id); }
    );
    std::sort(m_order.begin(), m_order.end(), [](EntityId a, EntityId b) { return a.slot() < b.slot(); });
    for (const EntityId id : m_order) {
        steer(ctx, id, scene.get<CharacterController>(id), scene.get<Rigidbody>(id));
    }

    m_noCapsule.endPass();
    m_spinnable.endPass();
}

void CharacterControllerSystem::steer(
    FrameContext& ctx,
    EntityId id,
    CharacterController& cc,
    Rigidbody& rb
) {
    Scene& scene = ctx.scene;
    // The server decided how this character stands. Only its capsule is fitted to that.
    Collider* shape = scene.tryGet<Collider>(id);
    if (!ctx.net.simulates(scene, id)) {
        if (shape) fitCapsule(cc, *shape);
        return;
    }
    if (rb.motion != Physics::Motion::Dynamic) {
        stopSteering(cc);
        return;
    }

    const Body body = measureBody(scene, id, cc, rb, shape);
    updateCrouch(cc, body, shape);
    Stride stride = standOn(scene, cc, rb, body, ctx.clock.fixedStep());
    warnOfBody(body.capsule, rb);

    if (stride.footing == Footing::Climbing) {
        steerClimb(cc, rb, stride);
    } else {
        updateStep(cc, rb, body, stride);
        glm::vec3 velocity = steerWalk(cc, rb, body, stride);
        jumpIfRequested(cc, stride, velocity);
        rb.linearVelocity = velocity + cc.groundVelocity;
    }
    publish(cc, stride);
}

void CharacterControllerSystem::warnOfBody(bool capsule, const Rigidbody& rb) {
    if (!capsule && m_noCapsule.report()) {
        LOG_WARNING(
            "CharacterController: an entity has no enabled capsule Collider - "
            "it will not climb steps"
        );
    }
    if (!rb.freezeRotation && m_spinnable.report()) {
        LOG_WARNING(
            "CharacterController: an entity's Rigidbody has freezeRotation off - "
            "contacts will topple it"
        );
    }
}

} // namespace Vkm::Engine
