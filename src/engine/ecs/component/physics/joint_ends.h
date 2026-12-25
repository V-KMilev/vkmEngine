#pragma once

#include <optional>

#include <glm/glm.hpp>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct Joint;
struct Transform;

/**
 * @brief Where a joint's two anchors are, in world space.
 */
struct JointEnds {
    glm::vec3                own;    ///< On the joint's own entity.
    std::optional<glm::vec3> other;  ///< On the connected entity. None while the joint is off.
};

/**
 * @brief Where the anchors of a joint are in the world, as the physics places them: without the scale of the entities.
 *
 * @param scene The scene that holds both entities.
 * @param id    The joint's entity.
 * @param joint The entity's Joint.
 * @param pose  The entity's Transform, relative to its parent.
 * @return The anchors. A joint to nothing or to its own entity is off.
 */
JointEnds jointEnds(const Scene& scene, EntityId id, const Joint& joint, const Transform& pose);

} // namespace Vkm::Engine
