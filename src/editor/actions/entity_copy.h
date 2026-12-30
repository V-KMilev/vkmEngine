#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

namespace EditorActions {

/**
 * @brief Stop what runs in a copied subtree, and make the copy of a prefab instance's part an addition to it.
 *
 * @param scene Holds the copy, which must already be under its parent.
 * @param root  The root of the copy.
 */
void readyCopy(Scene& scene, EntityId root);

} // namespace EditorActions

} // namespace Vkm::Engine
