#pragma once

#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct EditorCoreContext;

namespace EditorActions {

/**
 * @brief Stop what runs in a copied subtree, and take it out of the prefab instance that its original is in.
 *
 * @param scene Holds the copy, which must already be under its parent.
 * @param root  The root of the copy.
 */
void readyCopy(Scene& scene, EntityId root);

/**
 * @brief Build a prefab instance at the top of the scene, its root in the pose that the prefab was saved with.
 *
 * @param ec       The frame.
 * @param instance The prefab and the overrides to build with.
 * @return The instance's root. Null, with a toast, when it could not be built.
 */
EntityId buildInstance(EditorCoreContext& ec, const PrefabInstance& instance);

} // namespace EditorActions

} // namespace Vkm::Engine
