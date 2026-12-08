#include "ui/command_item.h"

#include <imgui.h>

#include "editor_core_context.h"
#include "editor_state.h"
#include "ui/editor_keys.h"

namespace Vkm::Engine {

bool commandItem(EditorCoreContext& ec, const char* label, EditorCommand command, bool on) {
    KeyBind EditorKeybinds::* key = keyOf(command);
    const KeyLabel shortcut = key ? keyLabel(ec.state.person.prefs.keybinds.*key) : KeyLabel{};
    if (!ImGui::MenuItem(label, key ? shortcut.buf : nullptr, on, canRun(ec, command))) return false;
    return runCommand(ec, command);
}

} // namespace Vkm::Engine
