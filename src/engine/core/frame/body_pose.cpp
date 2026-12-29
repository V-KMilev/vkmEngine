#include "core/frame/body_pose.h"

#include "base/math/rotation.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"

namespace Vkm::Engine {

BodyPose worldPoseOf(Scene& scene, EntityId id, const Transform& local) {
    BodyPose pose;
    pose.position = local.position;
    pose.rotation = local.rotation;

    const Hierarchy* link = scene.tryGet<Hierarchy>(id);
    if (!link || !link->parent()) return pose;
    const EntityId parent = link->parent();

    // One walk: the parent's chain is a prefix of this entity's.
    const glm::mat4 parentWorld = HierarchyOperations::computeWorldMatrix(scene, parent);
    const glm::mat4 selfWorld   = parentWorld * Transform::computeModelMatrix(local);

    pose.position    = glm::vec3(selfWorld[3]);
    pose.rotation    = Math::worldRotationOf(selfWorld);
    pose.parentWorld = parentWorld;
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
    // The turn from where it stands, made in the world and read under the parent: a mirroring parent's flip is no turn.
    const glm::quat was = Math::worldRotationOf(parentWorld * Transform::computeModelMatrix(local));
    // In double: under a thin parent, a float's rounding of the inverse alone would throw the body.
    const glm::dmat4 parentLocal = glm::inverse(glm::dmat4(parentWorld));
    local.position = glm::vec3(parentLocal * glm::dvec4(position, 1.0));
    if (rotation == was) return;
    const glm::mat4 turn = glm::mat4_cast(rotation * glm::conjugate(was));
    const glm::mat4 turnHere(parentLocal * glm::dmat4(turn * parentWorld));
    local.rotation = glm::normalize(Math::worldRotationOf(turnHere) * local.rotation);
}

} // namespace Vkm::Engine
