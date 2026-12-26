#include "system/physics/teleport.h"

#include <glm/glm.hpp>

#include "core/frame/body_pose.h"
#include "ecs/component/net/net_jumps.h"
#include "ecs/component/physics/character_controller.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

void teleport(Scene& scene, EntityId id, const Transform& to) {
    Transform* local = scene.tryGet<Transform>(id);
    if (!local) return;
    Rigidbody* self = scene.tryGet<Rigidbody>(id);
    const EntityId parent = HierarchyOperations::parentOf(scene, id);
    // Only a dynamic body waits under a parent shrunk to nearly nothing. Anything else stands there now.
    const bool waits = self && self->motion == Physics::Motion::Dynamic;
    const HierarchyOperations::Space space = waits
        ? HierarchyOperations::bodySpaceOf(scene, parent)
        : HierarchyOperations::spaceOf(scene, parent);
    placeAtWorldPose(*local, space.toWorld, to.position, to.rotation);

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
    if (self) self->teleportFacing = to.rotation;
    else ++scene.getOrAdd<NetJumps>(id).count;
}

} // namespace Vkm::Engine
