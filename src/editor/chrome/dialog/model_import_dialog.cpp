#include "chrome/dialog/model_import_dialog.h"

#include <string>
#include <vector>

#include "session/asset/file_import.h"
#include "editor_state.h"
#include "io/asset/asset_names.h"
#include "io/project/roots.h"

namespace Vkm::Engine {

void ModelImportDialog::draw(EditorState& state) {
    if (state.shell.requests.consume(Request::ImportModel)) {
        FilePicker::Options options;
        options.title      = "Import Model";
        options.root       = Roots::assets();
        options.recursive  = true;
        options.extensions.assign(MODEL_EXTENSIONS.begin(), MODEL_EXTENSIONS.end());
        options.hint       = "glTF / GLB / OBJ / FBX; Ctrl or Shift picks several";
        options.many       = true;
        options.bringsIn   = true;
        m_picker.open(options);
    }
    std::vector<std::string> picked;
    if (!m_picker.draw(picked)) return;
    FileImport::importFiles(picked, state);
}

} // namespace Vkm::Engine
