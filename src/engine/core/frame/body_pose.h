#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct Transform;

/**
 * @brief Where a body sits in the world, and its parent's matrix, which puts a solved pose back into its Transform.
 */
struct BodyPose {
    glm::vec3 position    = {0.0f, 0.0f, 0.0f};        ///< World position
    glm::quat rotation    = {1.0f, 0.0f, 0.0f, 0.0f};  ///< World orientation
    glm::mat4 parentWorld = glm::mat4(1.0f);           ///< Identity with no parent
};

/**
 * @brief Resolve an entity's world pose for physics.
 *
 * A parented body's chain of Transforms is walked, as WorldTransform is a frame stale here.
 *
 * @param scene The entity's scene.
 * @param id    The entity.
 * @param local The entity's Transform, already fetched.
 * @return The world pose, and the parent's matrix when there is one.
 */
BodyPose worldPoseOf(Scene& scene, EntityId id, const Transform& local);

/**
 * @brief Put a world pose into @p local, a Transform under @p parentWorld: worldPoseOf's inverse, under a mirroring parent too.
 *
 * A pose not turned keeps its rotation to the bit. Under a non-uniformly scaled parent the turn's shear is dropped, as Transform::fromModelMatrix drops it.
 *
 * @param local       Its position and rotation are written.
 * @param parentWorld Its parent's model matrix, which must have an inverse; identity with no parent.
 * @param position    World position.
 * @param rotation    World orientation.
 */
void placeAtWorldPose(
    Transform& local,
    const glm::mat4& parentWorld,
    const glm::vec3& position,
    const glm::quat& rotation
);

} // namespace Vkm::Engine
