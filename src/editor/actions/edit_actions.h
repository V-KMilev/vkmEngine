#pragma once

#include <vector>

#include "ecs/entity.h"
#include "undo/entity_commands.h"

namespace Vkm::Engine {

class Scene;
class ResourceManager;
struct EditorCoreContext;
struct EditorState;

/// What the editor does to the entities of a scene.
namespace EditorActions {

/**
 * @brief Move the active entity to the view's pose, as one undo step.
 *
 * Its scale stays.
 *
 * @param ec The frame.
 */
void alignWithView(EditorCoreContext& ec);

/**
 * @brief Drop each selected subtree onto what is below it, as one undo step.
 *
 * @param ec The frame.
 */
void dropToGround(EditorCoreContext& ec);

/**
 * @brief Delete an entity and its subtree as one undo step.
 *
 * @param state  Takes the undo step.
 * @param entity The root of the subtree.
 */
void deleteEntity(Scene& scene, EditorState& state, EntityId entity);

/**
 * @brief Whether an ancestor of @p id is selected.
 *
 * @param state Holds the selection.
 * @param id    The entity to test.
 * @return True when one is.
 */
bool hasSelectedAncestor(const Scene& scene, const EditorState& state, EntityId id);

/**
 * @brief The selected entities with no selected ancestor, in the Hierarchy's order.
 *
 * What moves, copies or deletes the selection goes over these, because each brings its subtree.
 *
 * @param state Holds the selection.
 * @return The entities, all alive.
 */
std::vector<EntityId> selectedRoots(const Scene& scene, const EditorState& state);

/**
 * @brief Put the roots of the selection under a new "Group" as one undo step, and select it.
 *
 * Refused with a toast when one of them is a part of a prefab instance.
 *
 * @param state Holds the selection, and takes the undo step.
 */
void groupSelection(Scene& scene, EditorState& state);

/**
 * @brief Delete the selected subtrees as one undo step.
 *
 * @param state Holds the selection, and takes the undo step.
 */
void deleteSelection(Scene& scene, EditorState& state);

/**
 * @brief Duplicate the selected subtrees as one undo step, and select the copies.
 *
 * A reference from one of them to another names the copy. The copies' cameras are inactive, their animations paused and their ragdolls at rest.
 *
 * @param ec      The frame.
 * @param inPlace Whether each copy stands where its source does. Otherwise it is moved along X.
 */
void duplicateSelection(EditorCoreContext& ec, bool inPlace = false);

/**
 * @brief Select every entity in the scene.
 *
 * The active one stays active.
 *
 * @param scene Holds the entities.
 * @param state Holds the selection.
 */
void selectAll(const Scene& scene, EditorState& state);

/**
 * @brief Undo the last step, if there is one (stepHistory).
 *
 * @param ec The frame.
 */
void undo(EditorCoreContext& ec);

/**
 * @brief Redo the step that was undone last, if there is one (stepHistory).
 *
 * @param ec The frame.
 */
void redo(EditorCoreContext& ec);

/**
 * @brief Move entities in the hierarchy as one undo step.
 *
 * Each keeps its world pose, and they stand in the order given.
 *
 * None is moved, and a toast says why, when one of them is a part of a prefab instance, or would go under itself or its own descendant. In an instance they stand after its parts.
 *
 * @param ec       The frame.
 * @param children The entities to move. None may be an ancestor of another.
 * @param to       The new parent, or null for the top of the scene, and the sibling to stand before, or null for last.
 * @param label    The text of the history entry.
 */
void reparent(
    EditorCoreContext& ec,
    const std::vector<EntityId>& children,
    const HierarchyPlace& to,
    const char* label
);

} // namespace EditorActions

} // namespace Vkm::Engine
