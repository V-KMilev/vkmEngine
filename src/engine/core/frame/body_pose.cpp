#include "core/frame/body_pose.h"

#include "base/math/rotation.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine {

BodyPose worldPoseOf(const Scene& scene, EntityId id, const Transform& local) {
    BodyPose pose;
    pose.position = local.position;
    pose.rotation = local.rotation;

    const Hierarchy* link = scene.tryGet<Hierarchy>(id);
    if (!link || !link->parent()) return pose;
    const EntityId parent = link->parent();

    pose.parentWorld = HierarchyOperations::computeWorldMatrix(scene, parent);
    pose.position    = glm::vec3(pose.parentWorld * glm::vec4(local.position, 1.0f));
    pose.rotation    = Math::worldRotationUnder(pose.parentWorld, local.rotation);
    return pose;
}

void placeAtWorldPose(
    Transform& local,
    const glm::mat4& parentWorld,
    const glm::vec3& position,
    const glm::quat& rotation
) {
    if (parentWorld == glm::mat4(1.0f)) {
        local.position = position;
        local.rotation = rotation;
        return;
    }
    // In double: under a thin parent, a float's rounding of the inverse alone would throw the body.
    const glm::dmat4 parentLocal = glm::inverse(glm::dmat4(parentWorld));
    local.position = glm::vec3(parentLocal * glm::dvec4(position, 1.0));
    if (rotation == Math::worldRotationUnder(parentWorld, local.rotation)) return;
    const glm::quat below = glm::conjugate(Math::worldRotationOf(parentWorld)) * rotation;
    local.rotation = Math::mirroredBy(parentWorld, glm::normalize(below));
}

} // namespace Vkm::Engine
