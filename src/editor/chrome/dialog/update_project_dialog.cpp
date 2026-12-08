#include "chrome/dialog/update_project_dialog.h"

#include <cstdio>
#include <optional>
#include <utility>

#include <imgui.h>

#include "editor_state.h"
#include "ui/editor_dialogs.h"

namespace Vkm::Engine {

void UpdateProjectDialog::draw(EditorState& state) {
    if (std::optional<ProjectToUpdate> asked = state.shell.requests.consume<ProjectToUpdate>()) {
        m_project = std::move(*asked);
        m_open    = true;
        std::snprintf(
            m_title,
            sizeof(m_title),
            "Made for %s %s###UpdateProject",
            VKM_ENGINE_NAME,
            m_project.engineVersion.c_str()
        );
    }
    if (!beginDialog(m_title, m_open)) return;

    ImGui::Text(
        "%s was made for %s %s, and this is %s.",
        m_project.name.c_str(),
        VKM_ENGINE_NAME,
        m_project.engineVersion.c_str(),
        VKM_ENGINE_VERSION
    );
    ImGui::Spacing();
    ImGui::TextDisabled(
        "A project's code builds only against the release it names. Update and Open moves it to this one "
        "with `vkm update`, and its code is built again; it may need changes to build."
    );
    ImGui::Spacing();

    if (dialogButtons(m_open, {"Update and Open"}) == DialogResult::Confirm) {
        state.shell.requests.post(VkmRun{{"update", m_project.root}, m_project.root, {}});
    }
    endDialog();
}

} // namespace Vkm::Engine
