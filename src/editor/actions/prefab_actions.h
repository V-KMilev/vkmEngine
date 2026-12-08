#pragma once

#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct EditorCoreContext;
struct EditorState;

namespace EditorActions {

/**
 * @brief The project's prefabs.
 *
 * @return Their paths relative to the project, sorted.
 */
std::vector<std::string> listPrefabs();

/**
 * @brief Write @p entity's subtree to a file in prefabs/, and make @p entity an instance of it.
 *
 * An instance is written over its own file, and every other instance of the file is built again from it. A file that was changed outside the editor is refused once (mayWriteOver).
 *
 * @param ec     The frame. Its toasts tell the result.
 * @param entity The root of the subtree.
 * @return True when the prefab was written.
 */
bool saveAsPrefab(EditorCoreContext& ec, EntityId entity);

/**
 * @brief Whether the open world names a prefab, in an instance or in the field of a behavior.
 *
 * @param scene The open world.
 * @param path  The prefab's file, relative to the project.
 */
bool isPrefabUsed(const Scene& scene, const std::string& path);

/**
 * @brief Rename a prefab or move it inside `prefabs/`, as moveFile() does.
 *
 * @param ec    The frame.
 * @param path  The prefab's file, relative to the project.
 * @param typed As for renameAsset().
 * @return Whether it was renamed. A toast says why not.
 */
bool renamePrefab(EditorCoreContext& ec, const std::string& path, const std::string& typed);

/**
 * @brief Delete a prefab's file, and clear the undo history.
 *
 * This cannot be undone. Refused with a toast in a play session, and while the open world or a file of the project names the prefab.
 *
 * @param ec   The frame.
 * @param path The prefab's file, relative to the project.
 * @return Whether it was deleted.
 */
bool deletePrefab(EditorCoreContext& ec, const std::string& path);

/**
 * @brief Make a prefab instance an ordinary subtree, as one undo step.
 *
 * @param ec   The frame.
 * @param root The root of the instance.
 */
void unpackPrefab(EditorCoreContext& ec, EntityId root);

/**
 * @brief Undo or redo a step, and build each instance that it brings back from its prefab's file again.
 *
 * The step holds the instance as it was built before, and the file may have changed since.
 *
 * @param ec   The frame.
 * @param step EditorActions::undo or EditorActions::redo.
 */
void stepHistory(EditorCoreContext& ec, void (*step)(Scene&, EditorState&));

/**
 * @brief Build an instance of a prefab at the top of the scene and select it, as one undo step.
 *
 * @param ec   The frame.
 * @param path The prefab's file, relative to the project or absolute.
 * @param at   The position of its root in the world.
 * @return The root of the instance, or null when it could not be built.
 */
EntityId placePrefab(EditorCoreContext& ec, const std::string& path, const glm::vec3& at);

} // namespace EditorActions

} // namespace Vkm::Engine
