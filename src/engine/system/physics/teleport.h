#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct Transform;

/**
 * @brief Put an entity somewhere else at once, with everything below it: at rest, awake, and drawn there as a cut at every end of a networked game.
 *
 * Every Rigidbody among them loses its velocities, and every CharacterController its ground, its coast and a jump asked for. To keep a speed, set the velocity again after the call. A FollowCamera whose target rides the entity's own body turns to look the way @p to faces. For a move that keeps the player's look, such as a blink, clear Rigidbody::teleportFacing after the call.
 *
 * @param scene The entity's scene.
 * @param id    What to move. With no Transform, nothing happens.
 * @param to    Where to, in world space. Its scale is not used.
 */
void teleport(Scene& scene, EntityId id, const Transform& to);

} // namespace Vkm::Engine
