#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

struct EditorCoreContext;
struct EditorState;
struct SectionedPicker;

/// The Create menu: one picker of the built-in entity kinds, the prefab picker and the model import.
namespace CreateMenu {

/**
 * @brief Fill @p picker with what Create offers, the recent kinds first.
 *
 * @param picker An empty picker.
 * @param state  Supplies the recently created kinds.
 * @param child  Whether the new entity goes under a parent. Only the built-in kinds are offered then.
 */
void gather(SectionedPicker& picker, const EditorState& state, bool child);

/**
 * @brief Draw Create's picker inside an open popup or menu, and act on a pick.
 *
 * The new entity is selected.
 *
 * @param picker The picker's state, which the caller keeps.
 * @param ec     Supplies the world, the assets and the editor state.
 * @param parent The entity that the new one goes under. With none, it is created where the view looks.
 */
void drawPicker(SectionedPicker& picker, EditorCoreContext& ec, EntityId parent = {});

/**
 * @brief Draw the same picker as a submenu: "Create", or "Create Child" when there is a parent.
 *
 * @param picker The picker's state, which the caller keeps.
 * @param ec     As in drawPicker.
 * @param parent As in drawPicker.
 */
void draw(SectionedPicker& picker, EditorCoreContext& ec, EntityId parent = {});

} // namespace CreateMenu

} // namespace Vkm::Engine
