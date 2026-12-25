#pragma once

#include "actions/editor_commands.h"

namespace Vkm::Engine {

struct EditorCoreContext;

/**
 * @brief Draw a menu item that runs @p command, with its key beside the label.
 *
 * It is grayed while the command cannot run.
 *
 * @param ec      What the command is checked against and runs on.
 * @param label   The item's text.
 * @param command A row of the action table.
 * @param on      Whether the item is ticked.
 * @return Whether the command ran.
 */
bool commandItem(EditorCoreContext& ec, const char* label, EditorCommand command, bool on = false);

} // namespace Vkm::Engine
