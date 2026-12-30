#include "system/physics/drawn_ahead.h"

#include <algorithm>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/geometry/rotation.h"
#include "vkm_physics/part.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/animation/bone_socket.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/hierarchy_operations.h"
#include "net/net_session.h"
#include "system/physics/physics_system.h"

namespace Vkm::Engine {

namespace {

thread_local std::vector<Physics::Part> t_parts;  ///< One body's.

uint32_t depthOf(const Scene& scene, EntityId id) {
    uint32_t depth = 0;
    for (EntityId at = id; (at = HierarchyOperations::parentOf(scene, at));) ++depth;
    return depth;
}

bool isUnderInterpolated(const Scene& scene, const NetSession& net, EntityId parent) {
    bool under = false;
    HierarchyOperations::forSelfAndAncestors(scene, parent, [&](EntityId at) {
        under = net.isInterpolated(scene, at);
        return !under;
    });
    return under;
}

// What the frame wrote since stays.
void restore(Transform& at, const Transform& drawn, const Transform& tick) {
    if (at.position == drawn.position) at.position = tick.position;
    if (at.rotation == drawn.rotation) at.rotation = tick.rotation;
    if (at.scale == drawn.scale)       at.scale    = tick.scale;
}

} // namespace

DrawnAhead::DrawnAhead()  = default;
DrawnAhead::~DrawnAhead() = default;

void DrawnAhead::carry(
    Scene& scene,
    const NetSession& net,
    float ahead,
    float tick,
    const std::vector<DrawnPose>& animated
) {
    m_due.clear();
    m_animated.clear();
    m_sockets.clear();
    m_epoch = scene.epoch();
    if (ahead <= 0.0f) return;

    PROFILE_SCOPE("DrawnAhead");
    const Physics::StepParams params = stepParamsOf(scene.physics(), tick);
    // Counted in steps, so a frame at the moment of a tick draws what the tick will give.
    const float stepsAhead = ahead / tick * static_cast<float>(stepsIn(tick));
    markInactive(scene, m_inactive);
    listDue(scene, net);

    // After every body's pose is read and before the first is moved, so that a body below one of these moves once.
    for (const DrawnPose& pose : animated) {
        Transform& at = scene.get<Transform>(pose.entity);
        m_animated.push_back({pose.entity, at, pose.local});
        at = pose.local;
    }

    // A body reads where its parents are drawn, so each depth waits for the one above.
    for (size_t first = 0; first < m_due.size();) {
        size_t end = first + 1;
        while (end < m_due.size() && m_due[end].depth == m_due[first].depth) ++end;
        Platform::parallelFor(end - first, [&](size_t i) { carryOne(scene, m_due[first + i], params, ahead, stepsAhead); });
        first = end;
    }

    scene.forEach<BoneSocket, Transform>([&](EntityId id, const BoneSocket&, const Transform& at) {
        m_sockets.push_back({id, HierarchyOperations::parentOf(scene, id), at});
    });
}

void DrawnAhead::listDue(Scene& scene, const NetSession& net) {
    // Every pose is read before any body is moved, and each parent comes before its children.
    const glm::vec3 still(0.0f);
    bool nested = false;
    scene.forEach<Rigidbody, Transform>([&](EntityId id, const Rigidbody& rb, const Transform& at) {
        if (rb.motion == Physics::Motion::Static || rb.sleeping) return;
        if (rb.linearVelocity == still && rb.angularVelocity == still) return;
        if (!net.simulates(scene, id)) return;
        const bool inactive   = id.slot() < m_inactive.size() && m_inactive[id.slot()];
        const EntityId parent = HierarchyOperations::parentOf(scene, id);
        // No pose can be put back under a parent scaled to nearly nothing, so the body is drawn where its tick left it.
        if (HierarchyOperations::isFlattened(scene, parent)) return;
        const bool callerMoves = inactive || rb.motion == Physics::Motion::Kinematic;
        // Its velocity includes the parent's move, and an interpolated parent stands where this frame falls already.
        if (callerMoves && isUnderInterpolated(scene, net, parent)) return;
        const uint32_t depth = parent ? depthOf(scene, id) : 0u;
        nested = nested || parent;
        Due due;
        due.entity      = id;
        due.parent      = parent;
        due.depth       = depth;
        due.rb          = &rb;
        due.pose        = worldPoseOf(scene, id, at);
        due.callerMoves = callerMoves;
        m_due.push_back(due);
    });
    if (nested) {
        const auto shallower = [](const Due& a, const Due& b) { return a.depth < b.depth; };
        std::stable_sort(m_due.begin(), m_due.end(), shallower);
    }
}

void DrawnAhead::carryOne(
    Scene& scene,
    Due& due,
    const Physics::StepParams& params,
    float ahead,
    float stepsAhead
) {
    const Rigidbody& rb = *due.rb;
    glm::vec3 position  = due.pose.position;
    glm::quat rotation  = due.pose.rotation;
    if (due.callerMoves) {
        // An Animation may have shrunk the parent to nothing since the tick.
        if (HierarchyOperations::isFlattened(scene, due.parent)) return;
        position += rb.linearVelocity * ahead;
        rotation = Physics::turned(rotation, rb.angularVelocity, ahead);
    } else {
        t_parts.clear();
        const Physics::Body body = stepBodyOf(scene, due.entity, rb, false, position, rotation, t_parts);
        // The checks that the physics makes before each step.
        const bool taken = Physics::unfit(params) == Physics::Unfit::None
            && Physics::unfit(body, t_parts, params) == Physics::Unfit::None;
        if (!taken) return;
        const Physics::Body on = Physics::coasted(body, t_parts, params, stepsAhead);
        if (on.position == position && on.rotation == rotation) return;
        position = on.position;
        rotation = on.rotation;
    }

    Transform& at = scene.get<Transform>(due.entity);
    due.tick = at;
    // Only the velocity of a body that its caller moves includes the parent's movement.
    const glm::mat4 under = due.callerMoves && due.parent
        ? HierarchyOperations::computeWorldMatrix(scene, due.parent)
        : due.pose.parentWorld;
    placeAtWorldPose(at, under, position, rotation);
    due.drawn = at;
    due.moved = true;
}

void DrawnAhead::putBack(Scene& scene) {
    // When the frame replaced the world, its entities were never moved.
    if (scene.epoch() == m_epoch) {
        // What was moved last goes back first, as an entity can be more than one of these. A socket that the frame took off its bone or put under another parent stays.
        for (const Placed& socket : m_sockets) {
            const bool held = scene.has<BoneSocket>(socket.entity)
                && HierarchyOperations::parentOf(scene, socket.entity) == socket.parent;
            if (!held) continue;
            if (Transform* at = scene.tryGet<Transform>(socket.entity)) *at = socket.tick;
        }
        for (const Due& due : m_due) {
            Transform* at = due.moved ? scene.tryGet<Transform>(due.entity) : nullptr;
            if (at) restore(*at, due.drawn, due.tick);
        }
        for (auto one = m_animated.rbegin(); one != m_animated.rend(); ++one) {
            if (Transform* at = scene.tryGet<Transform>(one->entity)) restore(*at, one->drawn, one->tick);
        }
    }
    m_due.clear();
    m_animated.clear();
    m_sockets.clear();
}

} // namespace Vkm::Engine
