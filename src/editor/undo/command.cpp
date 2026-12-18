#define VKM_LOG_CATEGORY "EDITOR"

#include "undo/command.h"

#include <string>

#include "vkm_log/logger.h"

#include "editor_state.h"

namespace Vkm::Engine {

void skipStep(EditorState& state, const char* label, const char* why) {
    LOG_ERROR("'%s' skipped: %s", label, why);
    state.shell.toasts.push(ToastKind::Error, std::string("'") + label + "' skipped: " + why);
}

} // namespace Vkm::Engine
