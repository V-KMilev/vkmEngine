#include "ecs/component/physics/joint_ends.h"

#include "ecs/component/physics/joint.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

JointEnds jointEnds(const Scene& scene, EntityId id, const Joint& joint, const Transform& pose) {
    JointEnds ends;
    ends.own = resolvedWorldPosition(scene, id, pose) + resolvedWorldRotation(scene, id, pose) * joint.anchor;
    const Transform* other = joint.connected != id ? scene.tryGet<Transform>(joint.connected) : nullptr;
    if (other) {
        ends.other = resolvedWorldPosition(scene, joint.connected, *other)
            + resolvedWorldRotation(scene, joint.connected, *other) * joint.connectedAnchor;
    }
    return ends;
}

} // namespace Vkm::Engine
