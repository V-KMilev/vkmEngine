#define VKM_LOG_CATEGORY "HIERARCHY"

#include "ecs/hierarchy_operations.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"

namespace Vkm::Engine::HierarchyOperations {

namespace {

template<typename T>
void ensure(Scene& scene, EntityId id) {
    if (!scene.has<T>(id)) scene.add(id, T{});
}

// Scene::remove does not compile for these two.
void leaveIfAlone(Scene& scene, EntityId entity) {
    const Hierarchy& node = scene.get<Hierarchy>(entity);
    if (node.parent() || node.firstChild()) return;
    scene.storage<Hierarchy>()->remove(entity.slot());
    scene.storage<WorldTransform>()->remove(entity.slot());
}

} // namespace

void setParent(Scene& scene, EntityId child, EntityId parent, EntityId before) {
    const bool alive = VKM_GUARD(
        scene.isAlive(child) && scene.isAlive(parent),
        "HierarchyOperations::setParent: an entity is dead"
    );
    if (!alive) return;
    if (!VKM_GUARD(child != parent, "HierarchyOperations::setParent: an entity cannot parent itself")) return;
    // A child without children cannot be above its parent, so a chain built leaf by leaf climbs nothing.
    const Hierarchy* own = scene.tryGet<Hierarchy>(child);
    if (own && own->firstChild() && isAncestorOf(scene, child, parent)) {
        LOG_WARNING("HierarchyOperations::setParent: cycle detected, ignoring");
        return;
    }

    removeFromParent(scene, child);

    // Added here, because HierarchySystem::resolve runs in parallel and must not add a component.
    ensure<Hierarchy>(scene, child);
    ensure<WorldTransform>(scene, child);
    ensure<Hierarchy>(scene, parent);
    ensure<WorldTransform>(scene, parent);

    Hierarchy& childH  = scene.get<Hierarchy>(child);
    Hierarchy& parentH = scene.get<Hierarchy>(parent);
    childH.m_parent = parent;

    Hierarchy* next = before != child ? scene.tryGet<Hierarchy>(before) : nullptr;
    if (next && next->m_parent == parent) {
        childH.m_prevSibling = next->m_prevSibling;
        childH.m_nextSibling = before;
        if (next->m_prevSibling) {
            scene.get<Hierarchy>(next->m_prevSibling).m_nextSibling = child;
        } else {
            parentH.m_firstChild = child;
        }
        next->m_prevSibling = child;
        return;
    }

    childH.m_prevSibling = parentH.m_lastChild;
    childH.m_nextSibling = {};
    if (parentH.m_lastChild) {
        scene.get<Hierarchy>(parentH.m_lastChild).m_nextSibling = child;
    } else {
        parentH.m_firstChild = child;
    }
    parentH.m_lastChild = child;
}

void removeFromParent(Scene& scene, EntityId entity) {
    Hierarchy* held = scene.tryGet<Hierarchy>(entity);
    if (!held || !held->m_parent) return;

    Hierarchy& h = *held;
    const EntityId left = h.m_parent;
    Hierarchy& parent = scene.get<Hierarchy>(left);
    if (h.m_prevSibling) scene.get<Hierarchy>(h.m_prevSibling).m_nextSibling = h.m_nextSibling;
    else                 parent.m_firstChild = h.m_nextSibling;
    if (h.m_nextSibling) scene.get<Hierarchy>(h.m_nextSibling).m_prevSibling = h.m_prevSibling;
    else                 parent.m_lastChild = h.m_prevSibling;

    h.m_parent      = {};
    h.m_prevSibling = {};
    h.m_nextSibling = {};

    leaveIfAlone(scene, entity);
    leaveIfAlone(scene, left);
}

namespace {

// An inverse divides by the determinant, which for one scale on every axis is its cube. Below this the cube is no normal float, and one over it may be infinite.
const float LEAST_WITH_INVERSE = std::cbrt(std::numeric_limits<float>::min());

// The world rounds a place, and under a scale s that rounding comes back 1/s times as large. Below this it takes more of a float's digits than it leaves.
const float LEAST_WITH_PLACES = std::sqrt(std::numeric_limits<float>::epsilon());

float leastAxis(const glm::vec3& scale) {
    const glm::vec3 size = glm::abs(scale);
    return std::min({size.x, size.y, size.z});
}

// Root first, in the order HierarchySystem::resolve multiplies, so both give the same bits.
template<typename ModelOf>
glm::mat4 multiplyChain(const Scene& scene, EntityId entity, ModelOf modelOf) {
    Detail::SearchQueue queue;
    std::vector<EntityId>& chain = queue.entries();
    forSelfAndAncestors(scene, entity, [&](EntityId at) {
        if (!scene.has<Transform>(at)) return false;
        chain.push_back(at);
        return true;
    });

    glm::mat4 worldMatrix(1.0f);
    for (auto at = chain.rbegin(); at != chain.rend(); ++at) {
        worldMatrix = worldMatrix * modelOf(scene.get<Transform>(*at));
    }
    return worldMatrix;
}

// Multiplied along the chain, as an inverse sees what the scales make together.
float leastScaleOf(const Scene& scene, EntityId entity) {
    float least = 1.0f;
    forSelfAndAncestors(scene, entity, [&](EntityId at) {
        const Transform* pose = scene.tryGet<Transform>(at);
        if (pose) least *= leastAxis(pose->scale);
        return pose != nullptr;
    });
    return least;
}

// The world matrix as if each axis scaled below @p limit were at 1. From the Transforms, because a matrix with two axes at zero no longer says how it was turned.
glm::mat4 computeUnflattened(const Scene& scene, EntityId entity, float limit) {
    float least = 1.0f;
    return multiplyChain(scene, entity, [&](Transform at) {
        for (int axis = 0; axis < 3; ++axis) {
            if (least * std::abs(at.scale[axis]) < limit) at.scale[axis] = 1.0f;
        }
        least *= leastAxis(at.scale);
        return Transform::computeModelMatrix(at);
    });
}

Space spaceDownTo(const Scene& scene, EntityId entity, float limit) {
    const glm::mat4 toWorld = leastScaleOf(scene, entity) < limit
        ? computeUnflattened(scene, entity, limit)
        : computeWorldMatrix(scene, entity);
    return {toWorld, glm::inverse(toWorld)};
}

} // namespace

glm::mat4 computeWorldMatrix(const Scene& scene, EntityId entity) {
    return multiplyChain(scene, entity, [](const Transform& at) { return Transform::computeModelMatrix(at); });
}

bool isFlattened(const Scene& scene, EntityId entity) {
    return leastScaleOf(scene, entity) < LEAST_WITH_PLACES;
}

Space spaceOf(const Scene& scene, EntityId entity) {
    return spaceDownTo(scene, entity, LEAST_WITH_INVERSE);
}

Space bodySpaceOf(const Scene& scene, EntityId entity) {
    return spaceDownTo(scene, entity, LEAST_WITH_PLACES);
}

Transform localTransformUnder(const Scene& scene, EntityId parent, const Transform& pose, EntityId from) {
    if (parent == from) return pose;
    // The scale goes past the matrix, which with two axes at zero no longer says how it was turned.
    const glm::mat4 unscaled = Transform::computeModelMatrix({pose.position, pose.rotation});
    const glm::mat4 world    = spaceOf(scene, from).toWorld * unscaled;
    Transform local = Transform::fromModelMatrix(spaceOf(scene, parent).fromWorld * world);
    local.scale *= pose.scale;
    return local;
}

namespace {

thread_local std::vector<EntityId> t_searchQueue;

} // namespace

Detail::SearchQueue::SearchQueue() {
    m_queue.swap(t_searchQueue);
}

Detail::SearchQueue::~SearchQueue() {
    m_queue.clear();
    t_searchQueue.swap(m_queue);
}

std::vector<EntityId> collectSubtree(const Scene& scene, EntityId root) {
    if (!scene.isAlive(root)) return {};

    std::vector<EntityId> out{root};
    for (size_t i = 0; i < out.size(); ++i) {
        forEachChild(scene, out[i], [&](EntityId child) { out.push_back(child); });
    }
    return out;
}

} // namespace Vkm::Engine::HierarchyOperations
