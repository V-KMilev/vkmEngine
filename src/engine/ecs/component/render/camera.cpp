#include "ecs/component/render/camera.h"

#include "ecs/scene.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"

namespace Vkm::Engine {

EntityId ActiveCamera::of(const Scene& scene) {
    if (scene.epoch() != m_epoch) {
        m_epoch = scene.epoch();
        m_held  = {};
    }
    const Camera* held = scene.tryGet<Camera>(m_held);
    if (held && held->active && scene.has<Transform>(m_held)) return m_held;

    m_held = findLowestSlot<Camera, Transform>(
        scene,
        [](EntityId, const Camera& camera, const Transform&) { return camera.active; }
    );
    return m_held;
}

CameraView viewThrough(
    const Camera& lens,
    const glm::vec3& position,
    const glm::quat& rotation,
    float aspect,
    std::optional<float> playerFov
) {
    Transform pose;
    pose.position = position;
    pose.rotation = rotation;
    return {Transform::computeView(pose), Camera::computeProjection(lens, aspect, playerFov), position};
}

std::optional<CameraView> viewThrough(const Scene& scene, EntityId entity, float aspect, std::optional<float> playerFov) {
    const Camera*    lens = scene.tryGet<Camera>(entity);
    const Transform* pose = scene.tryGet<Transform>(entity);
    if (!lens || !pose) return std::nullopt;
    const glm::vec3 position = resolvedWorldPosition(scene, entity, *pose);
    const glm::quat rotation = resolvedWorldRotation(scene, entity, *pose);
    return viewThrough(*lens, position, rotation, aspect, playerFov);
}

} // namespace Vkm::Engine
