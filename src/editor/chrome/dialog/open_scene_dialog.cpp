#include "chrome/dialog/open_scene_dialog.h"

#include <string>

#include "editor_state.h"
#include "io/project/roots.h"
#include "io/scene/scene_file.h"

namespace Vkm::Engine {

void OpenSceneDialog::draw(EditorState& state) {
    if (state.shell.requests.consume(Request::OpenScene)) {
        FilePicker::Options options;
        options.title      = "Open Scene";
        options.root       = Roots::scenes();
        options.extensions = {SCENE_EXTENSION};
        m_picker.open(options);
    }
    std::string picked;
    if (!m_picker.draw(picked)) return;
    state.shell.changes.request(WorldChange::Open, Roots::resolveProjectPath(picked).string());
}

} // namespace Vkm::Engine
