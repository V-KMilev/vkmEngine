#pragma once

#include <memory>

#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/transform.h"
#include "ecs/entity.h"

#include "undo/command.h"

namespace Vkm::Engine {

class Scene;
struct EditorCoreContext;

namespace EditorActions {

/// A copy and the step that undoes it.
struct Duplicate {
    EntityId                 entity;
    std::unique_ptr<Command> step;
};

/**
 * @brief The world pose of @p id.
 *
 * @param scene Holds the entity.
 * @param id    The entity.
 * @return Its world pose, or the identity when it has no Transform.
 */
Transform worldPoseOf(const Scene& scene, EntityId id);

/**
 * @brief Stop what runs in a copied subtree, and take it out of the prefab instance that its original is in.
 *
 * @param scene Holds the copy, which must already be under its parent.
 * @param root  The root of the copy.
 */
void readyCopy(Scene& scene, EntityId root);

/**
 * @brief Build a prefab instance.
 *
 * @param ec       The frame.
 * @param instance The prefab and the overrides to build with.
 * @param at       The pose of the instance, relative to @p parent.
 * @param parent   The parent, or null for the top of the scene.
 * @param label    The text of the history entry.
 * @return The instance and its step. Both are empty, with a toast, when it could not be built.
 */
Duplicate placeInstance(
    EditorCoreContext& ec,
    const PrefabInstance& instance,
    const Transform& at,
    EntityId parent,
    const char* label
);

} // namespace EditorActions

} // namespace Vkm::Engine
