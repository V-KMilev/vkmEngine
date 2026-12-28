#pragma once

#include <string>
#include <vector>

#include "ecs/entity.h"

namespace Vkm::Engine {

class CommandStack;
class Scene;
struct EditorCoreContext;
struct EditorState;
struct ViewAim;

namespace EditorActions {

/**
 * @brief The project's prefabs.
 *
 * @return Their paths relative to the project, sorted.
 */
std::vector<std::string> listPrefabs();

/**
 * @brief Write @p entity's subtree to a new file in prefabs/, named after the entity, and make @p entity an instance of it, as one undo step.
 *
 * An undo deletes the file too, but not while anything names it or once another program has changed it.
 *
 * The prefab that @p entity was an instance of stays as it is, with its other instances. A field that names an entity outside the subtree becomes an override of the instance, because a prefab cannot keep it.
 *
 * @param ec     The frame. Its toasts tell the result.
 * @param entity The root of the subtree.
 * @return True when the prefab was written.
 */
bool saveAsPrefab(EditorCoreContext& ec, EntityId entity);

/**
 * @brief Write an instance over its prefab's file, and build every other instance of the file again from it, as one undo step.
 *
 * An undo writes the old file back, but not over one that another program has changed since.
 *
 * A file that was changed outside the editor is refused once (mayWriteOver). A field that names an entity outside the instance stays its own, as saveAsPrefab() does it.
 *
 * @param ec   The frame. Its toasts tell the result.
 * @param root The root of the instance. Nothing happens for any other entity.
 * @return True when the prefab was written.
 */
bool applyToPrefab(EditorCoreContext& ec, EntityId root);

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
 * The step holds the instance as it was built before, and another program may have changed the file since.
 *
 * @param ec   The frame.
 * @param step CommandStack::undo or CommandStack::redo.
 */
void stepHistory(EditorCoreContext& ec, void (CommandStack::*step)(Scene&, EditorState&));

/**
 * @brief Build an instance of a prefab at the top of the scene, its root in the pose that the prefab was saved with.
 *
 * @param ec   The frame.
 * @param path The prefab's file, relative to the project or absolute.
 * @return The root of the instance. Null, with a toast, when it could not be built.
 */
EntityId buildInstance(EditorCoreContext& ec, const std::string& path);

/**
 * @brief Build an instance of a prefab at the top of the scene, where @p aim looks, and select it, as one undo step.
 *
 * Its root keeps the turn and the scale that the prefab was saved with.
 *
 * @param ec   The frame.
 * @param path The prefab's file, relative to the project or absolute.
 * @param aim  Where its root goes (ViewPlacement::place).
 * @return The root of the instance, or null when it could not be built.
 */
EntityId placePrefab(EditorCoreContext& ec, const std::string& path, const ViewAim& aim);

} // namespace EditorActions

} // namespace Vkm::Engine
