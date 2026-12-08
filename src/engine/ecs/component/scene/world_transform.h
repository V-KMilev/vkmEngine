#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct Transform;

/**
 * @brief The world matrix of an entity that has a parent or children, as HierarchySystem last worked it out.
 */
struct WorldTransform {
    glm::mat4 model = glm::mat4(1.0f);
};

/**
 * @brief The world matrix of an entity, as HierarchySystem last worked it out.
 *
 * HierarchyOperations::computeWorldMatrix gives it as it is right now.
 *
 * @param scene  The scene that holds the entity.
 * @param entity The entity.
 * @param local  The entity's Transform, used when it has no WorldTransform.
 * @return The world matrix.
 */
glm::mat4 resolvedWorldMatrix(const Scene& scene, EntityId entity, const Transform& local);

/**
 * @brief The world position of an entity, as HierarchySystem last worked it out.
 *
 * @param scene  The scene that holds the entity.
 * @param entity The entity.
 * @param local  The entity's Transform, used when it has no WorldTransform.
 * @return The world position.
 */
glm::vec3 resolvedWorldPosition(const Scene& scene, EntityId entity, const Transform& local);

/**
 * @brief The world rotation of an entity, as HierarchySystem last worked it out.
 *
 * @param scene  The scene that holds the entity.
 * @param entity The entity.
 * @param local  The entity's Transform, used when it has no WorldTransform.
 * @return The world rotation.
 */
glm::quat resolvedWorldRotation(const Scene& scene, EntityId entity, const Transform& local);

/**
 * @brief The world scale of an entity, as HierarchySystem last worked it out.
 *
 * @param scene  The scene that holds the entity.
 * @param entity The entity.
 * @param local  The entity's Transform, used when it has no WorldTransform.
 * @return The world scale. Read from a WorldTransform it is never negative, so a mirror is lost.
 */
glm::vec3 resolvedWorldScale(const Scene& scene, EntityId entity, const Transform& local);

} // namespace Vkm::Engine
