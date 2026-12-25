#pragma once

// The only file in app/ that names a graphics backend.

#include "editor/gl_editor_backend.h"
#include "gl_backend.h"

namespace Vkm::App {

using Backend       = Engine::GLBackend;        ///< The backend of the runtime.
using EditorBackend = Engine::GLEditorBackend;  ///< The runtime's, with the renderer for ImGui.

} // namespace Vkm::App
