#include "system/physics/query.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "vkm_physics/body.h"
#include "vkm_physics/geometry/bounds.h"
#include "vkm_physics/sweep.h"
#include "vkm_physics/tolerance.h"

#include "base/math/aabb.h"
#include "base/profiler.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/ragdoll.h"
#include "ecs/component/physics/rigidbody.h"
#include "core/frame/body_pose.h"
#include "core/frame/water/iced_water.h"

namespace Vkm::Engine {

namespace {

bool isIgnored(EntityId id, const QueryFilter& filter, const Ragdoll* ignoredRagdoll) {
    if (id == filter.ignore) return true;
    if (!ignoredRagdoll) return false;
    for (const RagdollBone& bone : ignoredRagdoll->bones) {
        if (bone.body == id) return true;
    }
    return false;
}

float boundingRadiusOf(const Scene& scene, EntityId id, const Collider& collider) {
    float radius = 0.0f;
    for (const ColliderPart& part : collider.parts) {
        const Physics::Part read = physicsPartOf(scene, id, part);
        const Physics::AABB local = Physics::partBounds(read);
        const glm::vec3 low  = glm::abs(read.center + local.min);
        const glm::vec3 high = glm::abs(read.center + local.max);
        radius = std::max(radius, glm::length(glm::max(low, high)));
    }
    return radius;
}

template <typename Within, typename Fn>
void forEachPart(Scene& scene, const QueryFilter& filter, Within&& within, Fn&& fn) {
    const SparseSet<Rigidbody>* rbStorage  = scene.storage<Rigidbody>();
    const SparseSet<Transform>* transforms = scene.storage<Transform>();
    const SparseSet<Collider>*  colliders  = scene.storage<Collider>();
    if (!rbStorage || !transforms || !colliders) return;
    const SparseSet<Hierarchy>* links = scene.storage<Hierarchy>();

    const Ragdoll* ignoredRagdoll = filter.ignore ? scene.tryGet<Ragdoll>(filter.ignore) : nullptr;
    const uint32_t count = static_cast<uint32_t>(rbStorage->size());
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t key = rbStorage->keyAt(i);
        if (!colliders->contains(key)) continue;
        const Collider& collider = colliders->get(key);
        if (!filter.sees(rbStorage->dataAt(i), collider) || !transforms->contains(key)) continue;

        const EntityId id = scene.liveAt(key);
        if (isIgnored(id, filter, ignoredRagdoll) || !collidesNow(scene, id, &collider)) continue;

        // Without a parent, the Transform is the world pose.
        const Transform& transform = transforms->get(key);
        glm::vec3 position = transform.position;
        glm::quat rotation = transform.rotation;
        if (links && links->contains(key) && links->get(key).parent()) {
            const BodyPose pose = worldPoseOf(scene, id, transform);
            position = pose.position;
            rotation = pose.rotation;
        }
        if (!within(position, boundingRadiusOf(scene, id, collider)) || hasFallen(scene, id)) continue;
        const Physics::Pose pose{position, glm::mat3_cast(rotation)};
        for (const ColliderPart& part : collider.parts) fn(id, physicsPartOf(scene, id, part), pose);
    }
}

// Of two at the same distance, the lower entity slot wins.
struct Nearest {
    glm::vec3             origin;
    glm::vec3             dir;
    float                 limit;
    std::optional<RayHit> best = std::nullopt;

    void offer(EntityId id, float distance, glm::vec3 normal) {
        if (distance > limit) return;
        if (best && distance == limit && id.slot() > best->entity.slot()) return;
        // No surface is nearest at the center of a ball. A normal that faces the caster lets it be pushed back out.
        if (glm::dot(normal, normal) <= glm::epsilon<float>()) normal = -dir;
        limit = distance;
        best  = RayHit{id, distance, origin + dir * distance, normal};
    }
};

template <typename PartTest>
std::optional<RayHit> sweepBodies(
    Scene& scene,
    const glm::vec3& origin,
    const glm::vec3& dir,
    float maxDistance,
    float radius,
    const QueryFilter& filter,
    PartTest testPart
) {
    Nearest nearest{origin, dir, maxDistance};
    // Whether the body's sphere comes close enough to the ray, as far as the nearest hit.
    const auto within = [&](const glm::vec3& at, float reach) {
        const float along   = std::clamp(glm::dot(at - origin, dir), 0.0f, nearest.limit);
        const glm::vec3 off = at - (origin + dir * along);
        const float outside = reach + radius + Physics::CONTACT_TOLERANCE;
        return glm::dot(off, off) <= outside * outside;
    };
    const auto test = [&](EntityId id, const Physics::Part& part, const Physics::Pose& pose) {
        Physics::Hit hit;
        if (testPart(part, pose, nearest.limit, hit)) nearest.offer(id, hit.t, hit.normal);
    };
    forEachPart(scene, filter, within, test);
    return nearest.best;
}

std::optional<glm::vec3> sweepDirection(const glm::vec3& direction, float maxDistance) {
    if (maxDistance <= 0.0f) return std::nullopt;
    const float lengthSq = glm::dot(direction, direction);
    // Refused only when the square of its length is too small or too large for a normal float.
    if (!(lengthSq >= std::numeric_limits<float>::min()) || !std::isfinite(lengthSq)) return std::nullopt;
    return direction / std::sqrt(lengthSq);
}

} // namespace

bool QueryFilter::sees(const Rigidbody& body, const Collider& collider) const {
    // As in collision, for a body on casterLayer that collides with layerMask.
    const bool layered = casterLayer == 0
        ? (body.layer & layerMask) != 0
        : Physics::layersCollide(casterLayer, layerMask, body.layer, body.collidesWith);
    const bool byMotion = body.motion == Physics::Motion::Dynamic ? hitDynamic : hitStatic;
    return layered && byMotion && collider.enabled && (hitTriggers || !collider.isTrigger);
}

std::optional<RayHit> raycast(
    Scene& scene,
    const glm::vec3& origin,
    const glm::vec3& direction,
    float maxDistance,
    const QueryFilter& filter
) {
    PROFILE_SCOPE("Physics/Raycast");

    const std::optional<glm::vec3> dir = sweepDirection(direction, maxDistance);
    if (!dir) return std::nullopt;

    const auto castRay = [&](
        const Physics::Part& part,
        const Physics::Pose& pose,
        float limit,
        Physics::Hit& hit
    ) {
        return Physics::sweepPart(part, pose, Physics::Cast{origin, *dir, 0.0f, limit}, hit);
    };
    const float ray = 0.0f;
    return sweepBodies(scene, origin, *dir, maxDistance, ray, filter, castRay);
}

std::optional<RayHit> spherecast(
    Scene& scene,
    const glm::vec3& origin,
    float radius,
    const glm::vec3& direction,
    float maxDistance,
    const QueryFilter& filter
) {
    PROFILE_SCOPE("Physics/Spherecast");

    if (radius <= 0.0f) return raycast(scene, origin, direction, maxDistance, filter);

    const std::optional<glm::vec3> dir = sweepDirection(direction, maxDistance);
    if (!dir) return std::nullopt;

    const auto castSphere = [&](
        const Physics::Part& part,
        const Physics::Pose& pose,
        float limit,
        Physics::Hit& hit
    ) {
        return Physics::sweepPart(part, pose, Physics::Cast{origin, *dir, radius, limit}, hit);
    };
    std::optional<RayHit> hit = sweepBodies(scene, origin, *dir, maxDistance, radius, filter, castSphere);

    // The hit is where the sphere's center stopped.
    if (hit) hit->point -= hit->normal * radius;
    return hit;
}

void overlapSphere(
    Scene& scene,
    const glm::vec3& center,
    float radius,
    std::vector<EntityId>& found,
    const QueryFilter& filter
) {
    PROFILE_SCOPE("Physics/OverlapSphere");
    found.clear();
    if (!(radius > 0.0f)) return;

    const auto within = [&](const glm::vec3& at, float reach) {
        const float outside = reach + radius + Physics::CONTACT_TOLERANCE;
        return glm::dot(at - center, at - center) <= outside * outside;
    };
    // A sphere that does not move. The parts of one body come one after another.
    const Physics::Cast standing{center, glm::vec3(0.0f, 1.0f, 0.0f), radius, 0.0f};
    const auto test = [&](EntityId id, const Physics::Part& part, const Physics::Pose& pose) {
        if (!found.empty() && found.back() == id) return;
        Physics::Hit hit;
        if (Physics::sweepPart(part, pose, standing, hit)) found.push_back(id);
    };
    forEachPart(scene, filter, within, test);
    std::sort(found.begin(), found.end(), [](EntityId a, EntityId b) { return a.slot() < b.slot(); });
}

void QueryParts::gather(Scene& scene, const QueryFilter& filter, const Math::AABB& around) {
    m_parts.clear();
    const auto place = [&](EntityId id, const Physics::Part& part, const Physics::Pose& pose) {
        // The part's box, turned into the world and grown by the tolerance that the test of a mesh uses.
        const glm::vec3 center = pose.position + pose.basis * part.center;
        const Physics::AABB placed = Physics::transform(pose.basis, center, Physics::partBounds(part));
        const glm::vec3 mid  = placed.center();
        const glm::vec3 half = placed.halfExtent() + glm::vec3(Physics::CONTACT_TOLERANCE);
        const bool meets = glm::all(glm::lessThanEqual(mid - half, around.max))
            && glm::all(glm::greaterThanEqual(mid + half, around.min));
        if (meets) m_parts.push_back({id, part, pose, mid, half});
    };
    const auto within = [&](const glm::vec3& at, float reach) {
        const glm::vec3 closest = glm::clamp(at, around.min, around.max);
        const float     outside = reach + Physics::CONTACT_TOLERANCE;
        return glm::dot(at - closest, at - closest) <= outside * outside;
    };
    forEachPart(scene, filter, within, place);
}

std::optional<RayHit> QueryParts::raycast(
    const glm::vec3& origin,
    const glm::vec3& direction,
    float maxDistance,
    EntityId ignore
) const {
    const std::optional<glm::vec3> dir = sweepDirection(direction, maxDistance);
    if (!dir) return std::nullopt;

    Nearest         nearest{origin, *dir, maxDistance};
    const glm::vec3 inverse = 1.0f / *dir;
    for (const Placed& placed : m_parts) {
        if (ignore && placed.entity == ignore) continue;
        const glm::vec3 low  = placed.mid - placed.half;
        const glm::vec3 high = placed.mid + placed.half;
        if (!Physics::rayMeetsBox(origin, inverse, low, high, nearest.limit)) continue;

        const Physics::Cast ray{origin, *dir, 0.0f, nearest.limit};
        Physics::Hit        hit;
        if (!Physics::sweepPart(placed.part, placed.pose, ray, hit)) continue;
        nearest.offer(placed.entity, hit.t, hit.normal);
    }
    return nearest.best;
}

} // namespace Vkm::Engine
