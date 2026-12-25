#include "system/physics/teleport.h"

#include <glm/glm.hpp>

#include "core/frame/body_pose.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

void teleport(Scene& scene, EntityId id, const Transform& to) {
    Transform* local = scene.tryGet<Transform>(id);
    if (!local) return;
    const EntityId parent = HierarchyOperations::parentOf(scene, id);
    placeAtWorldPose(*local, HierarchyOperations::spaceOf(scene, parent).toWorld, to.position, to.rotation);

    for (const EntityId part : HierarchyOperations::collectSubtree(scene, id)) {
        CharacterController* walk = scene.tryGet<CharacterController>(part);
        if (walk) CharacterController::stop(*walk);
        Rigidbody* body = scene.tryGet<Rigidbody>(part);
        if (!body) continue;
        body->linearVelocity  = glm::vec3(0.0f);
        body->angularVelocity = glm::vec3(0.0f);
        Rigidbody::wake(*body);
        Rigidbody::markTeleport(*body);
    }
    // After the mark, which forgets the last one.
    if (Rigidbody* body = scene.tryGet<Rigidbody>(id)) body->teleportFacing = to.rotation;
}

} // namespace Vkm::Engine
