#include "system/physics/push.h"

#include <vector>

#include "vkm_physics/body.h"
#include "vkm_physics/part.h"
#include "vkm_physics/stepper.h"

#include "core/frame/body_pose.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "system/physics/physics_system.h"

namespace Vkm::Engine {

void push(Scene& scene, EntityId id, const glm::vec3& impulse, const glm::vec3& at) {
    Rigidbody* rb = scene.tryGet<Rigidbody>(id);
    const Transform* local = scene.tryGet<Transform>(id);
    if (!rb || !local) return;

    const BodyPose pose = worldPoseOf(scene, id, *local);
    std::vector<Physics::Part> parts;
    const Physics::Body body  = stepBodyOf(scene, id, *rb, false, pose.position, pose.rotation, parts);
    const Physics::Body after = Physics::pushed(body, parts, impulse, at);
    rb->linearVelocity  = after.linearVelocity;
    rb->angularVelocity = after.angularVelocity;
}

} // namespace Vkm::Engine
