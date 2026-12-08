#include "system/physics/drawn_ahead.h"

#include <algorithm>
#include <iterator>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/geometry/rotation.h"

#include "base/profiler.h"
#include "base/reflect/field_count.h"
#include "ecs/scene.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/hierarchy_operations.h"
#include "net/net_session.h"
#include "system/physics/physics_system.h"

namespace Vkm::Engine {

namespace {

// A new field stops the build until sameStart(), sameParts() or sameSteps() compares it. Not compared are a Body's id, where its parts start, and what the step writes back.
static_assert(Reflect::FIELD_COUNT<Physics::Body> == 25, "a field added to a Body is one sameStart compares");
static_assert(Reflect::FIELD_COUNT<Physics::Part> == 7, "a field added to a Part is one sameParts compares");
static_assert(Reflect::FIELD_COUNT<Physics::StepParams> == 5, "a field added to StepParams is one sameSteps compares");

bool sameStart(const Physics::Body& a, const Physics::Body& b) {
    const bool settings = a.motion == b.motion && a.simulated == b.simulated && a.mass == b.mass
        && a.linearDamping == b.linearDamping && a.angularDamping == b.angularDamping
        && a.restitution == b.restitution && a.friction == b.friction && a.gravityScale == b.gravityScale
        && a.layer == b.layer && a.collidesWith == b.collidesWith && a.freezeRotation == b.freezeRotation
        && a.canSleep == b.canSleep && a.partCount == b.partCount && a.trigger == b.trigger
        && a.collides == b.collides;
    const bool motion = a.position == b.position && a.rotation == b.rotation
        && a.linearVelocity == b.linearVelocity && a.angularVelocity == b.angularVelocity
        && a.sleeping == b.sleeping && a.sleepTimer == b.sleepTimer && a.held == b.held;
    return settings && motion;
}

bool sameParts(const Physics::Part* a, const Physics::Part* b, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
        const bool same = a[i].shape == b[i].shape && a[i].center == b[i].center
            && a[i].halfExtents == b[i].halfExtents && a[i].radius == b[i].radius
            && a[i].halfHeight == b[i].halfHeight && a[i].mesh == b[i].mesh && a[i].grid == b[i].grid;
        if (!same) return false;
    }
    return true;
}

bool sameSteps(const Physics::StepParams& a, const Physics::StepParams& b) {
    return a.gravity == b.gravity && a.subSteps == b.subSteps && a.bouncePasses == b.bouncePasses && a.dt == b.dt
        && a.replaying == b.replaying;
}

uint32_t depthOf(const Scene& scene, EntityId id) {
    uint32_t depth = 0;
    for (EntityId at = id; (at = HierarchyOperations::parentOf(scene, at));) ++depth;
    return depth;
}

void copyMotion(Physics::Body& body, const Physics::Body& moved) {
    body.position        = moved.position;
    body.rotation        = moved.rotation;
    body.linearVelocity  = moved.linearVelocity;
    body.angularVelocity = moved.angularVelocity;
    body.sleeping        = moved.sleeping;
    body.sleepTimer      = moved.sleepTimer;
}

} // namespace

DrawnAhead::DrawnAhead()  = default;
DrawnAhead::~DrawnAhead() = default;

void DrawnAhead::carry(Scene& scene, const NetSession& net, float ahead, float tick) {
    m_carried.clear();
    m_sockets.clear();
    m_epoch = scene.epoch();
    if (ahead <= 0.0f) return;

    PROFILE_SCOPE("DrawnAhead");
    const Physics::StepParams params = stepParamsOf(scene.physics(), tick);
    const bool steps = Physics::unfit(params) == Physics::Unfit::None;
    // Counted in steps, so a frame at the moment of a tick draws what the tick will give.
    const float stepsAhead = ahead / tick * static_cast<float>(stepsIn(tick));
    markPosedByAnimation(scene, m_posed);
    listDue(scene, net);

    for (auto& [slot, coasting] : m_coasting) coasting.seen = false;
    for (const Due& due : m_due) {
        const Rigidbody& rb    = *due.rb;
        glm::vec3 position     = due.pose.position;
        glm::quat rotation     = due.pose.rotation;
        const bool callerMoves = due.posed || rb.motion == Physics::Motion::Kinematic;
        if (callerMoves) {
            position += rb.linearVelocity * ahead;
            rotation = Physics::turned(rotation, rb.angularVelocity, ahead);
        } else {
            if (!steps) continue;
            const Physics::Body body = coasted(scene, due, params, stepsAhead);
            if (body.position == position && body.rotation == rotation) continue;
            position = body.position;
            rotation = body.rotation;
        }

        Transform& at = scene.get<Transform>(due.entity);
        const Transform last = at;
        // Only the velocity of a body that its caller moves includes the parent's movement.
        const glm::mat4 under = callerMoves && due.parent
            ? HierarchyOperations::computeWorldMatrix(scene, due.parent)
            : due.pose.parentWorld;
        placeAtWorldPose(at, under, position, rotation);
        m_carried.push_back({due.entity, last, at});
    }
    for (auto it = m_coasting.begin(); it != m_coasting.end();) {
        it = it->second.seen ? std::next(it) : m_coasting.erase(it);
    }

    scene.forEach<BoneSocket, Transform>([&](EntityId id, const BoneSocket&, const Transform& at) {
        m_sockets.push_back({id, HierarchyOperations::parentOf(scene, id), at});
    });
}

void DrawnAhead::listDue(Scene& scene, const NetSession& net) {
    // Every pose is read before any body is moved, and each parent comes before its children.
    m_due.clear();
    const glm::vec3 still(0.0f);
    bool nested = false;
    scene.forEach<Rigidbody, Transform>([&](EntityId id, const Rigidbody& rb, const Transform& at) {
        if (rb.motion == Physics::Motion::Static || rb.sleeping) return;
        if (rb.linearVelocity == still && rb.angularVelocity == still) return;
        if (!net.simulates(scene, id)) return;
        const bool posed = id.slot() < m_posed.size() && m_posed[id.slot()];
        const EntityId parent = HierarchyOperations::parentOf(scene, id);
        const uint32_t depth = parent ? depthOf(scene, id) : 0u;
        nested = nested || parent;
        m_due.push_back({id, parent, depth, &rb, worldPoseOf(scene, id, at), posed});
    });
    if (nested) {
        const auto shallower = [](const Due& a, const Due& b) { return a.depth < b.depth; };
        std::stable_sort(m_due.begin(), m_due.end(), shallower);
    }
}

Physics::Body DrawnAhead::coasted(
    const Scene& scene,
    const Due& due,
    const Physics::StepParams& params,
    float steps
) {
    m_parts.clear();
    Physics::Body body = stepBodyOf(scene, due.entity, *due.rb, false, m_parts);
    body.position = due.pose.position;
    body.rotation = due.pose.rotation;

    // If the slot now has another body with the same values, it moves in the same way.
    Coasting& coasting = m_coasting[due.entity.slot()];
    const Physics::Part* parts = m_parts.data() + body.firstPart;
    const bool holds = sameStart(coasting.from, body)
        && sameParts(coasting.parts.data(), parts, body.partCount)
        && sameSteps(coasting.params, params) && static_cast<float>(coasting.whole) <= steps;
    // The check that the physics makes before each step.
    const auto stays = [&](const Physics::Body& at) {
        return Physics::unfit(at, m_parts, params) != Physics::Unfit::None;
    };
    if (!holds) coasting = {body, {parts, parts + body.partCount}, params, 0, body, stays(body), false};
    coasting.seen = true;

    // First the whole steps that are still missing, then the part of the next one.
    Physics::Body at = body;
    copyMotion(at, coasting.after);
    const int whole = static_cast<int>(steps);
    if (!coasting.stays && whole > coasting.whole) {
        at             = Physics::coasted(at, m_parts, params, static_cast<float>(whole - coasting.whole));
        coasting.after = at;
        coasting.whole = whole;
        coasting.stays = stays(at);
    }
    const float rest = steps - static_cast<float>(whole);
    if (coasting.stays || rest == 0.0f) return at;
    return Physics::coasted(at, m_parts, params, rest);
}

void DrawnAhead::putBack(Scene& scene) {
    // When the frame replaced the world, its entities were never moved.
    if (scene.epoch() == m_epoch) {
        for (const Carried& carried : m_carried) {
            Transform* at = scene.tryGet<Transform>(carried.entity);
            if (!at) continue;
            if (at->position == carried.drawn.position) at->position = carried.tick.position;
            if (at->rotation == carried.drawn.rotation) at->rotation = carried.tick.rotation;
        }
        // A socket that the frame took off its bone or put under another parent stays.
        for (const Placed& socket : m_sockets) {
            const bool held = scene.has<BoneSocket>(socket.entity)
                && HierarchyOperations::parentOf(scene, socket.entity) == socket.parent;
            if (!held) continue;
            if (Transform* at = scene.tryGet<Transform>(socket.entity)) *at = socket.tick;
        }
    }
    m_carried.clear();
    m_sockets.clear();
}

} // namespace Vkm::Engine
