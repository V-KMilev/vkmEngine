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
 * An edit that is not recorded as an override is lost when the scene is loaded again. The keys of components and fields are those of SceneSerializer, and not the Inspector's names.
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
 */
void revertComponent(EditorCoreContext& ec, EntityId id, const char* component);

/**
 * @brief Remove every override of the instance @p root as one undo step.
 *
 * Those of a component that the prefab no longer has are kept, with a toast.
 *
 * @param ec   As for revert().
 * @param root The root of the instance. Any other entity is ignored.
 */
void revertAll(EditorCoreContext& ec, EntityId root);

/**
 * @brief Show a toast that a component added to an instance, or removed from it, belongs to the prefab.
 *
 * Does nothing outside an instance.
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
 * The caller pushes the step.
 *
 * Defined in prefab_overrides.cpp for the components of VKM_SCENE_VALUE_COMPONENTS.
 *
 * @tparam T The component. Its key is sceneKey<T>().
 * @return The undo step, or null when the edit needs an ordinary one: outside an instance, for the Transform of the instance's root, for a component that the prefab does not have, and when no field that can be an override changed.
 */
template <typename T>
std::unique_ptr<Command> record(const ComponentEdit<T>& edit);

} // namespace PrefabOverrides

} // namespace Vkm::Engine
