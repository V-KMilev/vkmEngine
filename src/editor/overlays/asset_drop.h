#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

struct EditorContext;
struct EditorCoreContext;

namespace EditorActions {

/**
 * @brief Accept an asset or a prefab that is dragged from a tile onto the viewport.
 *
 * Call this inside the viewport's window. An asset other than a mesh goes to the entity under the cursor, or to the nearest ancestor that takes it. Anything else is placed where the cursor's ray meets the world.
 *
 * @param ec Its viewport rectangle must be set.
 */
void acceptViewportDrop(EditorContext& ec);

/**
 * @brief In the drop target of @p entity's row, give the entity the asset that is dropped, and select it.
 *
 * A kind that the entity does not take is not accepted (assignsTo).
 *
 * @param ec     Holds the world, the history and the selection.
 * @param entity The entity of the row.
 */
void acceptAssetOn(EditorCoreContext& ec, EntityId entity);

/**
 * @brief In a drop target with no entity, make an entity from the dropped asset or prefab where the view looks.
 *
 * @param ec Holds the world, the history and the selection, and where the view looks.
 */
void acceptAssetCreate(EditorCoreContext& ec);

} // namespace EditorActions

} // namespace Vkm::Engine
