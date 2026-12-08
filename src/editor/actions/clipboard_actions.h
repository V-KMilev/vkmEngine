#pragma once

namespace Vkm::Engine {

struct EditorCoreContext;

namespace EditorActions {

/**
 * @brief Copy the selected entities with their subtrees, for Paste.
 *
 * @param ec The frame.
 */
void copySelection(EditorCoreContext& ec);

/**
 * @brief Copy the selection, then delete it as one undo step.
 *
 * @param ec The frame.
 */
void cutSelection(EditorCoreContext& ec);

/**
 * @brief Paste what was copied as one undo step, and select it.
 *
 * In another world, it goes to the top of the scene.
 *
 * @param ec The frame.
 */
void paste(EditorCoreContext& ec);

} // namespace EditorActions

} // namespace Vkm::Engine
