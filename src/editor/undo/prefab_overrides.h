#pragma once

#include <memory>
#include <string>
#include <vector>

#include "ecs/entity.h"
#include "undo/command.h"

namespace Vkm::Engine {

class Scene;
struct EditorCoreContext;
struct EditorState;

template <typename T>
struct ComponentEdit;

/**
 * @brief Reads and writes the overrides of a prefab instance.
 *
 * An edit that is not recorded as an override is lost when the scene is loaded again. The keys of components and fields are those of SceneSerializer (PrefabOverride::field), and not the Inspector's names.
 */
namespace PrefabOverrides {

/**
 * @brief The fields of @p component that the instance overrides on the entity @p id.
 *
 * @param id        An entity of an instance, or its root.
 * @param component The component's key.
 * @return The fields' keys, in the order they are stored.
 */
std::vector<std::string> overriddenFields(const Scene& scene, EntityId id, const char* component);

/**
 * @brief Remove one override as an undo step, so that the field has the prefab's value again.
 *
 * Refused with a toast when the prefab no longer has the component.
 *
 * @param ec        Gives the world and its assets, and takes the undo step.
 * @param id        The overridden entity.
 * @param component The component's key.
 * @param field     The field's key.
 */
void revert(EditorCoreContext& ec, EntityId id, const char* component, const std::string& field);

/**
 * @brief Remove every override of @p component on the entity @p id as one undo step.
 *
 * Refused as in revert().
 *
 * @param ec        As for revert().
 * @param id        The overridden entity.
 * @param component The component's key.
 * @param prefix    Only the fields whose key begins with it, such as those of one behavior (ComponentSerializer::behaviorPrefix).
 */
void revertComponent(
    EditorCoreContext& ec,
    EntityId id,
    const char* component,
    const std::string& prefix = {}
);

/**
 * @brief Remove every override of the instance @p root as one undo step.
 *
 * Those of an entity or a component that the prefab no longer has go too.
 *
 * @param ec   As for revert().
 * @param root The root of the instance. Any other entity is ignored.
 */
void revertAll(EditorCoreContext& ec, EntityId root);

/**
 * @brief Show a toast that a component added to an instance's root or part, or removed from it, belongs to the prefab.
 *
 * Does nothing for any other entity, one that was added to an instance too.
 *
 * @param state     Gets the toast.
 * @param id        The entity that changed.
 * @param component The component's name, as the user sees it.
 * @param fate      Completes the text "'<component>' <fate>".
 */
void warnComponentIsPrefabs(
    const Scene& scene,
    EditorState& state,
    EntityId id,
    const char* component,
    const char* fate
);

/**
 * @brief Record the fields that @p edit changed as overrides of the instance.
 *
 * Defined in prefab_overrides.cpp for the components of VKM_SCENE_COMPONENTS.
 *
 * @tparam T The component. Its key is sceneKey<T>().
 * @return The undo step of the instance's overrides, to go beside the value's own (editStep). Null when nothing was recorded: for an entity that is not of a prefab, for the Transform of the instance's root, for a component or a behavior that the prefab does not have, when a behavior was added or removed, and when no field changed.
 */
template <typename T>
std::unique_ptr<Command> record(const ComponentEdit<T>& edit);

} // namespace PrefabOverrides

} // namespace Vkm::Engine
