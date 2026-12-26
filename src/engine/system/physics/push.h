#pragma once

#include <glm/glm.hpp>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief Push a body at a point of the world, as a shot, a kick or a blast does.
 *
 * It speeds up by the impulse over its mass, and off its center of mass the push spins it too. Only a Dynamic body takes one.
 *
 * @param scene   The entity's scene.
 * @param id      What to push. With no Rigidbody, nothing happens.
 * @param impulse The push, a force times the time it acts, kg m/s.
 * @param at      Where it pushes, in world space.
 */
void push(Scene& scene, EntityId id, const glm::vec3& impulse, const glm::vec3& at);

} // namespace Vkm::Engine
