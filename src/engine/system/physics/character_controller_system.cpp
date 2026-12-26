#include "system/physics/character_controller_system.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <utility>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "vkm_physics/body.h"
#include "vkm_physics/part.h"
#include "vkm_physics/tolerance.h"

#include "core/clock.h"
#include "base/event/event_bus.h"
#include "base/profiler.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/character_eye.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/physics_settings.h"
#include "net/net_session.h"
#include "base/math/axes.h"
#include "ecs/scene.h"
#include "core/frame/body_pose.h"
#include "system/physics/drawn_ahead.h"
#include "system/physics/physics_events.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

namespace {

constexpr float CLIMB_SIDE_SHARE = 0.5f;        ///< The share of moveInput's speed along a climbed face that is kept.
constexpr float CLIMB_LEAP_SHARE = 0.5f;        ///< A leap off a face goes away from it at this share of jumpSpeed.
constexpr float STEEPEST_STAIR   = 1.7320508f;  ///< The rise over the run of a stair of 60 degrees, the steepest that is walked.

// A character that was Grounded stays so over a crest, down a slope or down a step, as long as findGround() finds ground.
enum class Footing : uint8_t {
    Airborne,  ///< Nothing to walk on below it.
    Grounded,  ///< On ground that it can walk on.
    Thrown,    ///< Rising from a jump, a leap off a face, a pad or a blast, until gravity turns it. Never grounded.
    Stepping,  ///< Climbing a step up to stepTargetY, on the step, which carries it.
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

// The feet rest a little inside the ground they stand on.
bool isClimbable(float rise, float stepHeight) {
    return rise <= stepHeight + Physics::MAX_SINK;
}

// How far past an edge the capsule's foot must be to stand on it, at the steepest it walks on.
float ontoEdge(const Probe& probe) {
    return probe.radius * (1.0f - std::sqrt(1.0f - probe.slopeLimit * probe.slopeLimit));
}

// Whether a walkable face runs from here: the face that a ray straight down from @p from meets within @p depth, if a foot can stand on it.
std::optional<RayHit> walkableBelow(const Probe& probe, const glm::vec3& from, float depth) {
    const std::optional<RayHit> hit = raycast(probe.scene, from, -Math::WORLD_UP, depth, probe.filter);
    if (!hit || glm::dot(hit->normal, Math::WORLD_UP) < probe.slopeLimit) return std::nullopt;
    return hit;
}

struct Step {
    float     rise = 0.0f;
    glm::vec3 to{0.0f};     ///< The level way up it, of length 1.
    EntityId  tread;        ///< What the feet go up onto, which carries the climb.
    float     onto = 0.0f;  ///< How far the capsule goes along `to` to stand on the edge.
};

std::optional<Step> findStep(const Probe& probe, const glm::vec3& direction, float stepHeight) {
    const float onto = ontoEdge(probe);

    // The tread just past what stops the capsule, however narrow, as a stair's is, under the center of a sphere that just clears the highest step.
    const glm::vec3 mouth = probe.feet + Math::WORLD_UP * (stepHeight + probe.radius);
    const std::optional<RayHit> tread = walkableBelow(probe, mouth + direction * (probe.radius + onto), stepHeight + probe.radius);
    if (!tread) return std::nullopt;
    const float rise = tread->point.y - probe.feet.y;
    if (rise <= Physics::MAX_SINK || !isClimbable(rise, stepHeight)) return std::nullopt;

    // Room for that sphere to get as far past the edge, which a step met along a wall can still have ahead of the capsule.
    const std::optional<RayHit> riser = raycast(probe.scene, probe.feet + Math::WORLD_UP * (rise / 2.0f), direction, probe.radius + onto, probe.filter);
    const float ahead = riser ? glm::max(riser->distance - probe.radius, 0.0f) : 0.0f;
    if (spherecast(probe.scene, mouth, probe.radius - Physics::MAX_SINK, direction, ahead + onto, probe.filter)) return std::nullopt;
    return Step{rise, direction, tread->entity, ahead + onto};
}

// The face that a foot touching at @p point, by a contact of @p normal that has lifted it by @p lifted since, stands on: the face that runs from the point away from the foot, which is the contact's own on a slope, and a tread's at the tread's edge. None when no walkable face does.
std::optional<RayHit> faceAt(const Probe& probe, const glm::vec3& point, const glm::vec3& normal, float lifted) {
    // From the height of the foot's center down to its sole, inside the room the capsule fills: a contact that the step met while the foot was lower puts the point above the face.
    const float above    = probe.radius * normal.y;
    const glm::vec3 from = point - Math::leveled(normal) * Physics::MAX_SINK + Math::WORLD_UP * above;
    return walkableBelow(probe, from, probe.radius + Physics::MAX_SINK + lifted);
}

// Whether a step is still under a capsule held level with its top, @p topY: the first thing a sphere swept down from there meets is at that height.
bool stepUnder(const Probe& probe, float topY) {
    const glm::vec3 center = probe.feet + Math::WORLD_UP * probe.radius;
    const std::optional<RayHit> met = spherecast(
        probe.scene,
        center,
        probe.radius - Physics::MAX_SINK,
        -Math::WORLD_UP,
        probe.radius,
        probe.filter
    );
    return met && met->point.y >= topY - Physics::MAX_SINK;
}

bool roomToStand(const Probe& probe, float halfHeight, float standing) {
    const glm::vec3 top = probe.feet + Math::WORLD_UP * (probe.radius + 2.0f * halfHeight);
    const float rise    = 2.0f * (standing - halfHeight);
    return !spherecast(probe.scene, top, probe.radius - Physics::MAX_SINK, Math::WORLD_UP, rise, probe.filter);
}

struct Ground {
    EntityId  entity;
    glm::vec3 normal{0.0f, 1.0f, 0.0f};  ///< Of the face it stands on, never of an edge.
    float     gap = 0.0f;                ///< How far the capsule is free to go down to it.
};

// What the foot stands on, or comes down to, within @p depth. An edge holds it while the contact leans no further than a slope it walks on, and past that while a walkable face lies on below the edge, as a stair's next tread does.
std::optional<Ground> findGround(const Probe& probe, float depth) {
    if (depth <= 0.0f) return std::nullopt;
    const glm::vec3 center = probe.feet + Math::WORLD_UP * probe.radius;
    const std::optional<RayHit> met = spherecast(
        probe.scene,
        center,
        probe.radius - Physics::MAX_SINK,
        -Math::WORLD_UP,
        depth + probe.radius,
        probe.filter
    );
    if (!met) return std::nullopt;
    if (met->distance == 0.0f && met->normal.y < probe.slopeLimit) {
        // The tick took it into something beside it, deeper than it rests in anything, which hides the ground from the sphere: what is under its middle holds it.
        const std::optional<RayHit> under = walkableBelow(probe, center, probe.radius + depth);
        if (!under) return std::nullopt;
        return Ground{under->entity, under->normal, glm::max(under->distance - probe.radius / under->normal.y, 0.0f)};
    }
    if (met->normal.y <= 0.0f) return std::nullopt;

    // The capsule is MAX_SINK wider than the swept sphere, so it meets the point that much sooner along the contact's normal.
    const float drop = met->distance - Physics::MAX_SINK / met->normal.y;
    if (drop > depth) return std::nullopt;
    const bool level = Math::leveled(met->normal) == glm::vec3(0.0f);
    std::optional<RayHit> face = level ? met : faceAt(probe, met->point, met->normal, 0.0f);
    if (face && met->normal.y < probe.slopeLimit) {
        // Too far over the edge to stand on it: the foot rolls off, down to the face past it.
        const glm::vec3 past = met->point + Math::leveled(met->normal) * Physics::MAX_SINK;
        face = walkableBelow(probe, past, past.y - probe.feet.y + depth);
    }
    if (!face) return std::nullopt;
    return Ground{face->entity, face->normal, glm::max(drop, 0.0f)};
}

struct Carry {
    glm::vec3 velocity{0.0f};  ///< Of the point under the feet, in m/s.
    float     spin = 0.0f;     ///< How fast it turns about the up axis, in rad/s.
};

// The velocity of the ground's point under the feet, with its surface's run across @p normal, a static belt's too. A character's run under it is left out: the rider's own surface runs with it (stepBodyOf).
Carry carriedBy(Scene& scene, EntityId under, const glm::vec3& feet, const glm::vec3& normal) {
    const Rigidbody* body  = scene.tryGet<Rigidbody>(under);
    const Transform* local = scene.tryGet<Transform>(under);
    if (!body || !local) return {};
    const bool moves = body->motion != Physics::Motion::Static;
    if (!moves && body->surfaceVelocity == glm::vec3(0.0f)) return {};

    const BodyPose  pose = worldPoseOf(scene, under, *local);
    const glm::vec3 run  = pose.rotation * body->surfaceVelocity;
    Carry carry;
    carry.velocity = run - normal * glm::dot(run, normal);
    if (!moves) return carry;
    // Both velocities are of the body's origin.
    const glm::vec3 lever = feet - pose.position;
    carry.velocity += body->linearVelocity + glm::cross(body->angularVelocity, lever);
    carry.spin = glm::dot(body->angularVelocity, Math::WORLD_UP);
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

// The vertical speed that keeps @p level on ground with @p normal.
float riseAlong(const glm::vec3& level, const glm::vec3& normal) {
    return -glm::dot(level, normal) / glm::max(normal.y, glm::epsilon<float>());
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

// The half length of the straight part of a capsule of @p radius in @p stance. @p standing is that half length standing, and the most it can be.
float halfHeightIn(const CharacterController& cc, Stance stance, float radius, float standing) {
    const auto shortHalf = [&](float height) { return glm::clamp(height * 0.5f - radius, 0.0f, standing); };
    switch (stance) {
        case Stance::Standing: return standing;
        case Stance::Crouched: return shortHalf(cc.crouchHeight);
        case Stance::Prone:    return shortHalf(cc.proneHeight);
        case Stance::Count:    break;
    }
    return standing;
}

// Standing always; the others only as the game turned them on.
bool allowed(const CharacterController& cc, Stance stance) {
    switch (stance) {
        case Stance::Standing: return true;
        case Stance::Crouched: return cc.canCrouch;
        case Stance::Prone:    return cc.canGoProne;
        case Stance::Count:    break;
    }
    return false;
}

// From standing to the lowest.
constexpr Stance STANCES[] = {Stance::Standing, Stance::Crouched, Stance::Prone};
static_assert(std::size(STANCES) == static_cast<size_t>(Stance::Count));

size_t rankOf(Stance stance) {
    const auto found = std::find(std::begin(STANCES), std::end(STANCES), stance);
    return static_cast<size_t>(found - std::begin(STANCES));
}

// The feet stay where they are.
void fitCapsule(CharacterController& cc, Collider& collider) {
    for (ColliderPart& part : collider.parts) {
        if (part.shape != ColliderShape::Capsule) continue;
        const float standing  = cc.standingHalfHeight > 0.0f ? cc.standingHalfHeight : part.halfHeight;
        const float wanted    = halfHeightIn(cc, cc.stance, part.radius, standing);
        part.center.y        += wanted - part.halfHeight;
        part.halfHeight       = wanted;
        cc.standingHalfHeight = cc.stance != Stance::Standing ? standing : 0.0f;
        return;
    }
}

struct Body {
    Probe probe;               ///< The feet and the radius are only valid when `probed` is true.
    glm::vec3 at{0.0f};        ///< Its entity's place, in the world.
    float halfHeight = 0.0f;   ///< Half the length of the capsule's straight part.
    bool  capsule    = false;  ///< Whether it has an enabled capsule collider.
    bool  probed     = false;  ///< Whether steps, ground and headroom can be looked for.
    float height     = 0.0f;   ///< Of its feet, or of the body itself where it has none to look from, as a world Y.
};

// The server may have set `stance` in a snapshot.
Body measureBody(Scene& scene, EntityId id, CharacterController& cc, const Rigidbody& rb, Collider* shape) {
    if (shape) fitCapsule(cc, *shape);

    const float slopeLimit = cc.slopeLimit();
    const std::optional<Capsule> capsule = shape && shape->enabled ? capsuleOf(*shape) : std::nullopt;
    const Transform* local = scene.tryGet<Transform>(id);

    const float radius = capsule ? capsule->radius : 0.0f;
    Body body{Probe{scene, bodyFilter(id, rb), glm::vec3(0.0f), radius, slopeLimit}};
    body.halfHeight = capsule ? capsule->halfHeight : 0.0f;
    body.capsule    = capsule.has_value();
    body.probed     = capsule && local && capsule->radius > 0.0f;
    if (!local) return body;
    // In world space, like stepTargetY. The Transform of a character under a parent is not.
    const BodyPose pose = worldPoseOf(scene, id, *local);
    body.at     = pose.position;
    body.height = pose.position.y;
    if (body.probed) {
        body.probe.feet = pose.position + pose.rotation * capsule->center
            - Math::WORLD_UP * (capsule->halfHeight + capsule->radius);
        body.height = body.probe.feet.y;
    }
    return body;
}

// A character gets down at once, and rises only as far as an allowed stance with room above it.
void updatePosture(CharacterController& cc, const Body& body, Collider* shape) {
    const float standing = cc.standingHalfHeight;
    const bool  sized    = body.probed && standing > 0.0f;
    const auto roomFor = [&](Stance stance) {
        const float half = halfHeightIn(cc, stance, body.probe.radius, standing);
        return !sized || half <= body.halfHeight || roomToStand(body.probe, body.halfHeight, half);
    };
    const size_t heldRank = rankOf(cc.stance);
    size_t rank = rankOf(allowed(cc, cc.wantedStance) ? cc.wantedStance : Stance::Standing);
    while (rank < heldRank && !(allowed(cc, STANCES[rank]) && roomFor(STANCES[rank]))) ++rank;
    cc.stance = STANCES[rank];
    if (shape) fitCapsule(cc, *shape);
}

struct Stride {
    Footing   from     = Footing::Airborne;  ///< As the last tick left it.
    Footing   footing  = Footing::Airborne;  ///< As this tick finds it.
    bool      grounded = false;              ///< Whether it is on ground that it can walk on, or on a step it climbs.
    bool      touching = false;              ///< Whether what it touches holds it up.
    glm::vec3 flatInput{0.0f};               ///< moveInput without its vertical part.
    glm::vec3 lastCarry{0.0f};               ///< The velocity of the ground that carried it in the last tick.
    EntityId  ground;                        ///< What it stands on, while `grounded`.
    float     dt       = 0.0f;               ///< The tick's length in seconds.

    std::optional<glm::vec3> rolledOn;  ///< The normal of what its walk along its ground ran into, where it can walk on that too, such as a low edge or a ramp.

    std::optional<float> snapGap;  ///< How far below its feet the ground is that it is kept on. No value when it touches its ground or has none.
    std::optional<Step>  step;     ///< The step met in this tick, which a climb starts up.
};

// Where it wants to go: on as it coasts, or as it is asked.
glm::vec3 wayOf(const CharacterController& cc, const Stride& stride) { return cc.coasting() ? cc.coastVelocity : stride.flatInput; }

// A speed that moves the body less than the contact tolerance in a tick counts as none.
float unseenSpeed(const Stride& stride) {
    return Physics::CONTACT_TOLERANCE / stride.dt;
}

// How fast its falling speeds up, in m/s^2.
float pullOn(const Scene& scene, const Rigidbody& rb) {
    return glm::max(-glm::dot(scene.physics().gravity, Math::WORLD_UP) * rb.gravityScale, 0.0f);
}

// How fast the feet go up a step: a whole step in stepClimbTime, and no slower than @p level rises up the steepest slope it walks, so that they keep up with a stair no steeper.
float stepRate(const CharacterController& cc, const Probe& probe, const glm::vec3& level) {
    const float lean = std::sqrt(glm::max(1.0f - probe.slopeLimit * probe.slopeLimit, 0.0f));
    const float rise = glm::length(glm::vec2(level.x, level.z)) * lean / glm::max(probe.slopeLimit, glm::epsilon<float>());
    return glm::max(cc.stepHeight / cc.stepClimbTime, rise);
}

// How fast they go down one: as fast as up, and no slower than @p level sinks down the steepest stair, or a run down it would leave the ground.
float stepDownRate(const CharacterController& cc, const Probe& probe, const glm::vec3& level) {
    return glm::max(stepRate(cc, probe, level), glm::length(glm::vec2(level.x, level.z)) * STEEPEST_STAIR);
}

// Whether a climb has brought the feet up to its step's top, as deep as a body rests in what holds it.
bool upThere(const CharacterController& cc, const Probe& probe) {
    return probe.feet.y >= cc.stepTargetY - Physics::MAX_SINK;
}

// Up, it holds there over the step till it stands, as the walk takes it over the edge. A tick that took it no further ends it: lower, one it did not rise in, as under a ceiling, and up there one it went no further onto the step in, as against a wall. So do a walk turned from the step and a step gone from under the foot.
bool climbGoesOn(const CharacterController& cc, const Rigidbody& rb, const Body& body, const Stride& stride) {
    if (!body.probed) return false;
    const glm::vec3 way = wayOf(cc, stride);
    const bool up = upThere(cc, body.probe);
    const glm::vec3 moved = rb.linearVelocity - cc.groundVelocity;
    const bool stalled = up ? glm::dot(moved, cc.stepPush) <= 0.0f : moved.y <= 0.0f;
    const bool gone    = up && !stepUnder(body.probe, cc.stepTargetY);
    const bool onward  = glm::dot(way, cc.stepVelocity) > 0.0f;
    return onward && !(up && stride.touching) && !stalled && !gone;
}

// The step that @p way meets where the last tick left the character standing: on the ground, or at the top of a climb. The contact that met it may have lifted the body already.
std::optional<Step> stepMet(const CharacterController& cc, const Rigidbody& rb, const Body& body, const Stride& stride, const glm::vec3& way) {
    const bool up       = stride.from == Footing::Stepping && upThere(cc, body.probe);
    const bool standing = stride.from == Footing::Grounded || up;
    const bool pushing  = glm::dot(way, way) > 0.0f && glm::dot(rb.blockNormal, Math::WORLD_UP) < body.probe.slopeLimit;
    const bool mounting = body.probed && cc.stepHeight > 0.0f;
    if (!standing || !pushing || !mounting) return std::nullopt;

    // Toward what stops it, which may stand aslant of its way. A ceiling has no side to walk up, and what it walks away from is no step.
    const glm::vec3 to = -Math::leveled(rb.blockNormal);
    if (glm::dot(to, way) > 0.0f) {
        if (const std::optional<Step> step = findStep(body.probe, to, cc.stepHeight)) return step;
    }
    // Else on along it, as what stops it may be a wall beside the step.
    const glm::vec3 along = deflectAlongBlock(way, rb.blockNormal, body.probe.slopeLimit);
    if (glm::dot(along, along) == 0.0f) return std::nullopt;
    return findStep(body.probe, glm::normalize(along), cc.stepHeight);
}

// A climb starts from the footing that the last tick left. A coast goes the way the last tick left it, as the contact has taken its speed into the step. @p rising is how fast it leaves what it touches.
Footing footingNow(
    const CharacterController& cc,
    const Rigidbody& rb,
    const Body& body,
    Stride& stride,
    float rising
) {
    if (cc.climbing) return Footing::Climbing;
    if (stride.from == Footing::Thrown && rising > pullOn(body.probe.scene, rb) * stride.dt) return Footing::Thrown;
    const glm::vec3 way = wayOf(cc, stride);
    const bool climbs   = stride.from == Footing::Stepping && climbGoesOn(cc, rb, body, stride);
    // Up there, a further step is climbed on.
    if (!climbs || upThere(cc, body.probe)) stride.step = stepMet(cc, rb, body, stride, way);
    if (stride.step || climbs) return Footing::Stepping;
    return stride.touching ? Footing::Grounded : Footing::Airborne;
}

std::optional<glm::vec3> rolledOnto(const CharacterController& cc, const Rigidbody& rb, const Stride& stride, float slopeLimit) {
    if (stride.from != Footing::Grounded || !rb.supportBody) return std::nullopt;
    const glm::vec3 way   = wayOf(cc, stride);
    const glm::vec3 along = way + Math::WORLD_UP * riseAlong(way, cc.groundNormal);
    // Along an edge, half over its side, the most level contact is that edge's, and what it ran into holds it up.
    for (const glm::vec3& normal : {rb.blockNormal, rb.supportNormal}) {
        const bool walkable = glm::dot(normal, Math::WORLD_UP) >= slopeLimit;
        if (walkable && glm::dot(along, normal) < -unseenSpeed(stride)) return normal;
    }
    return std::nullopt;
}

// Whether two faces that are each too steep to stand on hold it between them, as over a gap or where a slope meets a wall: what they push it aside cancels. One that its round foot has all but slipped past holds nothing.
bool isAstride(const Rigidbody& rb, const Probe& probe) {
    const glm::vec3 held = deflectAlongBlock(rb.supportNormal, rb.blockNormal, probe.slopeLimit);
    return rb.supportNormal.y * probe.radius > Physics::MAX_SINK && held.y >= probe.slopeLimit * glm::length(held);
}

Stride standOn(Scene& scene, CharacterController& cc, const Rigidbody& rb, const Body& body, float dt) {
    Stride stride;
    stride.from      = footingOf(cc);
    stride.flatInput = {cc.moveInput.x, 0.0f, cc.moveInput.z};
    stride.lastCarry = cc.groundVelocity;
    stride.dt        = dt;

    const bool walkable = glm::dot(rb.supportNormal, Math::WORLD_UP) >= body.probe.slopeLimit;
    stride.touching = rb.supportBody && (walkable || isAstride(rb, body.probe));
    stride.rolledOn = rolledOnto(cc, rb, stride, body.probe.slopeLimit);
    // The ground's normal is a face's, as an edge has none of its own to walk along. Level ground has no edge to look past.
    glm::vec3 normal = stride.rolledOn.value_or(walkable ? rb.supportNormal : Math::WORLD_UP);
    if (stride.touching && body.probed && Math::leveled(normal) != glm::vec3(0.0f)) {
        const glm::vec3 point = body.probe.feet + (Math::WORLD_UP - normal) * body.probe.radius;
        const float lifted    = stride.rolledOn ? glm::max(rb.linearVelocity.y, 0.0f) * dt : 0.0f;
        if (const std::optional<RayHit> face = faceAt(body.probe, point, normal, lifted)) normal = face->normal;
    }

    // Steering is relative to the ground, so its velocity is taken off here and added again afterwards.
    Carry carry;
    if (stride.touching && body.probed) carry = carriedBy(scene, rb.supportBody, body.probe.feet, normal);
    const float rising = stride.touching ? glm::dot(rb.linearVelocity - carry.velocity, normal) : rb.linearVelocity.y;
    stride.footing  = footingNow(cc, rb, body, stride, rising);
    stride.grounded = stride.footing == Footing::Grounded || stride.footing == Footing::Stepping;
    if (stride.footing == Footing::Stepping) {
        // A climb is on the step that it climbs, which carries it.
        stride.ground = stride.step ? stride.step->tread : cc.groundEntity;
        carry         = carriedBy(scene, stride.ground, body.probe.feet, cc.groundNormal);
    } else {
        stride.ground   = rb.supportBody;
        cc.groundNormal = stride.grounded ? normal : Math::WORLD_UP;
    }
    // It stays grounded when there is ground within a step below. A coast, which nobody walks, only as far down as a step goes in a tick, as over a crest or down a slope.
    if (stride.from == Footing::Grounded && stride.footing == Footing::Airborne && body.probed) {
        const glm::vec3 over  = rb.linearVelocity - cc.groundVelocity;
        const float     depth = cc.coasting() ? glm::min(stepDownRate(cc, body.probe, over) * stride.dt, cc.stepHeight) : cc.stepHeight;
        if (const std::optional<Ground> ground = findGround(body.probe, depth)) {
            stride.footing  = Footing::Grounded;
            stride.grounded = true;
            stride.ground   = ground->entity;
            stride.snapGap  = ground->gap;
            cc.groundNormal = ground->normal;
            carry           = carriedBy(scene, ground->entity, body.probe.feet, ground->normal);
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
        velocity        = Math::WORLD_UP * cc.jumpSpeed + climb.out * (CLIMB_LEAP_SHARE * cc.jumpSpeed);
        stride.footing  = Footing::Thrown;
        stride.grounded = false;
    }
    cc.climbing       = false;
    cc.jumpRequested  = false;
    cc.slideRequested = false;
    cc.coastVelocity  = glm::vec3(0.0f);
    cc.measuredSpeed  = glm::length(glm::vec3(velocity.x, 0.0f, velocity.z));
    rb.linearVelocity = velocity;
}

// A coast is read back from the body, so the physics step's grip and slopes act on it. A wall it ran into keeps only the part along it, as the contact also rubbed and bounced. A shove is speed beyond what was asked, what the controller gave and how much faster the carrying ground got, as at a landing on a moving deck.
void updateCoast(CharacterController& cc, const Rigidbody& rb, const Body& body, const Stride& stride) {
    const glm::vec3 over  = rb.linearVelocity - cc.groundVelocity;
    const glm::vec3 level = {over.x, 0.0f, over.z};
    const float speed     = glm::length(level);
    const float unseen    = unseenSpeed(stride);
    const float asked     = glm::length(stride.flatInput);
    const bool footed     = stride.footing == Footing::Grounded || stride.footing == Footing::Stepping;

    const glm::vec3 carryChange = cc.groundVelocity - stride.lastCarry;
    const float newCarry = glm::length(glm::vec2(carryChange.x, carryChange.z));
    const bool shoved = speed - glm::max(asked, cc.measuredSpeed + newCarry) > unseen;
    const bool slides = cc.slideRequested && cc.canSlide && footed && cc.stance == Stance::Crouched
        && !cc.jumpRequested && (speed > unseen || asked > 0.0f);
    if (cc.coasting()) {
        const glm::vec3 alongWall = deflectAlongBlock(
            cc.coastVelocity,
            rb.blockNormal,
            body.probe.slopeLimit
        );
        const bool ranInto = glm::length(alongWall - cc.coastVelocity) > unseen;
        if (stride.footing != Footing::Stepping) cc.coastVelocity = ranInto ? alongWall : level;
    } else if (slides) {
        const glm::vec3 way = speed > unseen ? level / speed : stride.flatInput / asked;
        cc.coastVelocity = way * glm::max(speed, cc.slideSpeed);
    } else if (cc.canBeShoved && shoved) {
        cc.coastVelocity = level;
    }
    cc.slideRequested = false;
    if (glm::length(cc.coastVelocity) <= glm::max(asked, unseen)) cc.coastVelocity = glm::vec3(0.0f);
}

// Turned toward moveInput only as fast as steering turns in the air, and slowed at coastDrag.
glm::vec3 coastOn(CharacterController& cc, const Stride& stride) {
    const float speed = glm::length(cc.coastVelocity);
    const glm::vec3 way    = cc.coastVelocity / speed;
    const glm::vec3 across = stride.flatInput - way * glm::dot(stride.flatInput, way);
    const float turn  = cc.acceleration * glm::max(cc.airControl, 0.0f) * stride.dt;
    const float reach = glm::length(across);
    const glm::vec3 turned = way * speed + (reach > turn ? across * (turn / reach) : across);
    const float kept = glm::max(speed - glm::max(cc.coastDrag, 0.0f) * stride.dt, 0.0f);
    cc.coastVelocity = turned * (kept / glm::length(turned));
    return cc.coastVelocity;
}

void steerToward(
    const CharacterController& cc,
    const Stride& stride,
    const glm::vec3& target,
    glm::vec3& velocity
) {
    // A fixed step and no easing, so that `acceleration` is in m/s^2 at every speed.
    const float rate = cc.acceleration * (stride.grounded ? 1.0f : glm::max(cc.airControl, 0.0f));

    const glm::vec3 delta = target - velocity;
    const float distance = glm::length(delta);
    const float step     = rate * stride.dt;
    const bool tiny    = distance <= unseenSpeed(stride);
    const bool clamped = distance > step && !tiny;
    velocity += clamped ? delta * (step / distance) : delta;
}

// The rise itself ends the contact with the step. The climb keeps aside the level velocity it came with, the coast or the walk steered on as in any tick, and meanwhile pushes no faster than that onto the edge, enough to set the foot on it by the climb's end: more would shove a loose step away.
void climbStep(CharacterController& cc, const Body& body, const Stride& stride, const glm::vec3& walked) {
    // A climb on from the top of another goes with the walk which that one kept aside.
    glm::vec3 walk = stride.from == Footing::Stepping ? cc.stepVelocity : glm::vec3(walked.x, 0.0f, walked.z);
    steerToward(cc, stride, stride.flatInput, walk);
    cc.stepVelocity = cc.coasting() ? cc.coastVelocity : walk;
    cc.stepTargetY  = body.probe.feet.y + stride.step->rise;
    const float climbTime = glm::max(stride.step->rise / stepRate(cc, body.probe, cc.stepVelocity), stride.dt);
    cc.stepPush = stride.step->to * glm::min(glm::length(cc.stepVelocity), stride.step->onto / climbTime);
}

// Up at the climb's rate with the push, and on top with the velocity it came with. It makes up for what gravity takes off its way in the tick, or it would end short of the top.
glm::vec3 climbVelocity(const CharacterController& cc, const Rigidbody& rb, const Body& body, float dt) {
    const float remaining = cc.stepTargetY - body.probe.feet.y;
    const glm::vec3 level = remaining > Physics::MAX_SINK ? cc.stepPush : cc.stepVelocity;
    const float rate = glm::min(remaining / dt, stepRate(cc, body.probe, cc.stepVelocity));
    return {level.x, rate + pullOn(body.probe.scene, rb) * dt / 2.0f, level.z};
}

glm::vec3 steerWalk(CharacterController& cc, const Rigidbody& rb, const Body& body, const Stride& stride, const glm::vec3& walked) {
    const bool stepping = stride.footing == Footing::Stepping;
    const bool coasting = cc.coasting();
    glm::vec3 velocity  = rb.linearVelocity - cc.groundVelocity;
    // What it can walk over takes nothing off its walk, which goes on as fast in the world, up to a wall behind it.
    if (stride.rolledOn && stride.footing == Footing::Grounded) {
        velocity = deflectAlongBlock(walked + stride.lastCarry - cc.groundVelocity, rb.blockNormal, body.probe.slopeLimit);
    }
    // A climb that ends on top gives back the walk that it kept aside. A throw goes on as it is.
    const bool climbEnds = stride.from == Footing::Stepping && !stepping && stride.footing != Footing::Thrown;
    if (climbEnds && upThere(cc, body.probe)) velocity = {cc.stepVelocity.x, velocity.y, cc.stepVelocity.z};
    // Before the slope is applied, so that the slope follows the final direction.
    glm::vec3 target = coasting ? coastOn(cc, stride) : stride.flatInput;
    if (!stepping) target = deflectAlongBlock(target, rb.blockNormal, body.probe.slopeLimit);
    // As set, so that the next tick sees whether it ran into a wall.
    if (coasting) cc.coastVelocity = {target.x, 0.0f, target.z};

    // Off the ground, only gravity changes the vertical speed.
    target.y = stride.grounded ? riseAlong(target, cc.groundNormal) : velocity.y;
    if (coasting) velocity = target;
    else          steerToward(cc, stride, target, velocity);

    // Keep a grounded character on its ground: that gives the rise alone, so a slope takes nothing off the walk, and it goes down to it no faster than down a step.
    if (stride.footing == Footing::Grounded) {
        const float down = stride.snapGap ? glm::min(*stride.snapGap / stride.dt, stepDownRate(cc, body.probe, target)) : 0.0f;
        velocity.y = riseAlong({velocity.x, 0.0f, velocity.z}, cc.groundNormal) - down;
    }

    // Set directly, as by acceleration it would be too slow when the character leaves its ground.
    if (stepping) velocity = climbVelocity(cc, rb, body, stride.dt);

    // The climb's rise goes wherever it ends, or it would carry the character on upward like a jump, and so would a rise along the edge it stands on.
    if (climbEnds) velocity.y = glm::min(velocity.y, 0.0f);

    // A climb is paced as the walk that it came with.
    const glm::vec3 paced = stepping ? cc.stepVelocity : velocity;
    cc.measuredSpeed = glm::length(glm::vec3(paced.x, 0.0f, paced.z));
    return velocity;
}

// Thrown at once, because the contact with the ground is still there in the next tick. The request is always cleared, or a held button would jump again at the next landing.
void jumpIfRequested(CharacterController& cc, Stride& stride, glm::vec3& velocity) {
    if (!cc.jumpRequested) return;
    if (stride.grounded && cc.stance != Stance::Prone) {
        velocity.y      = cc.jumpSpeed;
        stride.footing  = Footing::Thrown;
        stride.grounded = false;
    }
    cc.jumpRequested = false;
}

// Its vertical velocity, and in a climb how far the climb holds back its level walk too.
glm::vec3 heaveOf(const CharacterController& cc, const Rigidbody& rb, const Stride& stride) {
    const glm::vec3 walk = stride.footing == Footing::Stepping ? cc.groundVelocity + cc.stepVelocity : rb.linearVelocity;
    return {rb.linearVelocity.x - walk.x, rb.linearVelocity.y, rb.linearVelocity.z - walk.z};
}

// An edge, a step and a landing move a character at once. A view that it carries goes on from where that was headed, as fast, and settles.
void glideOn(CharacterController& cc, const Rigidbody& rb, const Body& body, const Stride& stride) {
    CharacterController::Glide& glide = cc.glide;
    if (!glide.headedTo) return;
    glide.left = cc.glideAfter(stride.dt);
    // In the air a ceiling ends a rise for the view too.
    const bool footed = stride.from == Footing::Grounded || stride.from == Footing::Stepping;
    if (!footed && !stride.grounded) return;
    // A wall stops the view as it stops the character, but for the riser of a step that it climbs.
    const glm::vec3 off = *glide.headedTo - body.at;
    glide.left.gap += stride.footing == Footing::Stepping ? off : deflectAlongBlock(off, rb.blockNormal, body.probe.slopeLimit);
    // How it leaves its ground is its own doing.
    if (stride.grounded) glide.left.speed += glide.heave - heaveOf(cc, rb, stride);
}

// Where the tick sends it, for the next one to see what moved it off its way.
void noteWay(CharacterController& cc, const Rigidbody& rb, const Body& body, const Stride& stride) {
    cc.glide.headedTo = body.at + rb.linearVelocity * stride.dt;
    cc.glide.heave    = heaveOf(cc, rb, stride);
}

// By how far it fell and not how fast: the edge that it walks off already turns its walk downward.
bool isAirborne(const CharacterController& cc, const Body& body, const Stride& stride) {
    if (stride.footing != Footing::Airborne) return stride.footing == Footing::Thrown;
    return cc.airborne || !isClimbable(cc.fallFromY - body.height, cc.stepHeight);
}

void publish(CharacterController& cc, const Body& body, const Stride& stride) {
    const bool falling = stride.footing == Footing::Airborne;
    cc.fallFromY    = falling ? glm::max(cc.fallFromY, body.height) : body.height;
    cc.airborne     = isAirborne(cc, body, stride);
    cc.grounded     = stride.grounded;
    cc.groundEntity = stride.grounded ? stride.ground : EntityId{};
    cc.jumping      = stride.footing == Footing::Thrown;
    cc.stepping     = stride.footing == Footing::Stepping;
}

// An end that does not simulate the character has only `grounded` and the body's velocity: it looks under the feet for the ground, as deep as a step that steering climbs (findStep), and what the ground does not carry is the walk.
void readShown(Scene& scene, CharacterController& cc, const Rigidbody& rb, const Body& body) {
    std::optional<Ground> ground;
    if (cc.grounded && body.probed) ground = findGround(body.probe, cc.stepHeight + Physics::MAX_SINK);
    const Carry carry = ground ? carriedBy(scene, ground->entity, body.probe.feet, ground->normal) : Carry{};
    cc.groundEntity   = ground ? ground->entity : EntityId{};
    cc.groundVelocity = carry.velocity;
    cc.groundSpin     = carry.spin;
    const glm::vec3 walk = rb.linearVelocity - carry.velocity;
    cc.measuredSpeed     = glm::length(glm::vec2(walk.x, walk.z));
}

// How high the eye @p id is in its parent @p seconds after the last tick, as `gap`, and how fast it rises. Below no character with a capsule it stays where it is.
Math::Settling<float> eyeAfter(
    const Scene& scene,
    EntityId id,
    const CharacterEye& eye,
    const Transform& at,
    float seconds
) {
    const EntityId character = HierarchyOperations::parentOf(scene, id);
    const CharacterController* cc = scene.tryGet<CharacterController>(character);
    const Collider* shape = scene.tryGet<Collider>(character);
    const std::optional<Capsule> capsule = cc && shape ? capsuleOf(*shape) : std::nullopt;
    if (!capsule || capsule->radius <= 0.0f) return {at.position.y, 0.0f};

    const float standing = cc->standingHalfHeight > 0.0f ? cc->standingHalfHeight : capsule->halfHeight;
    const float half     = capsule->halfHeight + capsule->radius;
    const float share    = half / (standing + capsule->radius);
    const float feet     = capsule->center.y - half;
    const float height   = feet + (eye.standing.value_or(at.position.y) - feet) * share - eye.drop;
    if (eye.easeTime <= 0.0f) return {height, 0.0f};
    const Math::Settling<float> left = Math::settled(
        Math::Settling<float>{at.position.y - height, eye.speed},
        Math::TENTH_LEFT / eye.easeTime,
        seconds
    );
    return {height + left.gap, left.speed};
}

// At every end, as the stance travels.
void easeEyes(Scene& scene, float dt) {
    scene.forEach<CharacterEye, Transform>([&](EntityId id, CharacterEye& eye, Transform& at) {
        if (!eye.standing) eye.standing = at.position.y;
        const Math::Settling<float> after = eyeAfter(scene, id, eye, at, dt);
        at.position.y = after.gap;
        eye.speed     = after.speed;
    });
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
    // A tick that is run again has moved the eyes and said its landings.
    if (ctx.net.isReplaying()) return;
    easeEyes(scene, ctx.clock.fixedStep());
    reportLandings(ctx);
}

void CharacterControllerSystem::gatherDrawnEyes(
    const Scene& scene,
    float ahead,
    std::vector<DrawnPose>& poses
) {
    if (ahead <= 0.0f) return;
    scene.forEach<CharacterEye, Transform>([&](EntityId id, const CharacterEye& eye, const Transform& at) {
        Transform drawn = at;
        drawn.position.y = eyeAfter(scene, id, eye, at, ahead).gap;
        if (drawn.position.y != at.position.y) poses.push_back({id, drawn});
    });
}

void CharacterControllerSystem::reportLandings(FrameContext& ctx) {
    Scene& scene = ctx.scene;
    if (scene.epoch() != m_world) m_falls.clear();
    m_world = scene.epoch();

    for (const Fall& fall : m_falls) {
        const CharacterController* cc = scene.tryGet<CharacterController>(fall.entity);
        const Rigidbody* rb = scene.tryGet<Rigidbody>(fall.entity);
        if (!cc || !rb || !cc->grounded || rb->teleports != fall.teleports) continue;
        const glm::vec3 at = worldPoseOf(scene, fall.entity, scene.get<Transform>(fall.entity)).position;
        const float rise   = carriedBy(scene, cc->groundEntity, at, cc->groundNormal).velocity.y;
        ctx.events.enqueue(LandingEvent{fall.entity, cc->groundEntity, glm::max(fall.speed + rise, 0.0f)});
    }

    m_falls.clear();
    for (const EntityId id : m_order) {
        const Rigidbody& rb = scene.get<Rigidbody>(id);
        if (!scene.get<CharacterController>(id).airborne) continue;
        m_falls.push_back({id, rb.teleports, -rb.linearVelocity.y});
    }
}

void CharacterControllerSystem::steer(
    FrameContext& ctx,
    EntityId id,
    CharacterController& cc,
    Rigidbody& rb
) {
    Scene& scene = ctx.scene;
    const glm::vec3 walk   = std::exchange(cc.walkVelocity, glm::vec3(0.0f));
    const glm::vec3 walked = cc.coasting() ? cc.coastVelocity : walk;
    // The server decided how this character stands. Its capsule is fitted to that, and what it stands on and its walk are read, outside a replay, which would read the same.
    Collider* shape = scene.tryGet<Collider>(id);
    if (!ctx.net.simulates(scene, id)) {
        const Body body = measureBody(scene, id, cc, rb, shape);
        if (!ctx.net.isReplaying()) readShown(scene, cc, rb, body);
        cc.glide = {};
        return;
    }
    if (rb.motion != Physics::Motion::Dynamic || hasFallen(scene, id)) {
        // A jump pressed meanwhile must not happen once the character moves again.
        CharacterController::stop(cc);
        return;
    }

    const Body body = measureBody(scene, id, cc, rb, shape);
    updatePosture(cc, body, shape);
    Stride stride = standOn(scene, cc, rb, body, ctx.clock.fixedStep());
    if (!body.capsule && m_noCapsule.report()) {
        reportError(
            "Physics",
            described(scene, id),
            "it has no enabled capsule Collider, so it climbs no step, cannot crouch and is not carried by what it stands on"
        );
    }

    if (stride.footing == Footing::Climbing) {
        steerClimb(cc, rb, stride);
    } else {
        if (stride.step) climbStep(cc, body, stride, walked);
        updateCoast(cc, rb, body, stride);
        glm::vec3 velocity = steerWalk(cc, rb, body, stride, walked);
        jumpIfRequested(cc, stride, velocity);
        rb.linearVelocity = velocity + cc.groundVelocity;
    }
    publish(cc, body, stride);
    // A tick that is run again was seen already.
    if (!ctx.net.isReplaying()) glideOn(cc, rb, body, stride);
    noteWay(cc, rb, body, stride);
    rb.tickVelocity = rb.linearVelocity;
    // Coasting, the body rubs its ground as any body does.
    cc.walkVelocity = cc.walkOf(rb.linearVelocity);
}

} // namespace Vkm::Engine
