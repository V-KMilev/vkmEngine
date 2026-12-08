#include "chrome/dialog/save_scene_as_dialog.h"

#include <cfloat>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

#include <imgui.h>

#include "editor_state.h"
#include "io/project/roots.h"
#include "io/scene/scene_file.h"
#include "session/scene_session.h"
#include "ui/editor_context.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

// Adds a scene's extension when it is missing: the Open Scene picker lists no other file.
std::string fileNameOf(const std::string& typed) {
    const size_t first = typed.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    std::string name = typed.substr(first, typed.find_last_not_of(" \t") - first + 1);
    if (std::filesystem::path(name).extension() != SCENE_EXTENSION) name += SCENE_EXTENSION;
    return name;
}

} // namespace

void SaveSceneAsDialog::draw(EditorContext& ec) {
    if (ec.state.shell.requests.consume(Request::SaveSceneAs)) {
        m_open = true;
        if (!m_name[0]) std::snprintf(m_name, sizeof(m_name), "%s%s", DEFAULT_STEM, SCENE_EXTENSION);
    }
    const bool wasOpen = m_open;
    if (beginDialog("Save Scene As", m_open)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-FLT_MIN);
        // ImGui takes the Enter key itself while the field is active.
        const bool enterCommit = ImGui::InputText(
            "##SaveAsName",
            m_name,
            sizeof(m_name),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll
        );

        const std::string name = fileNameOf(m_name);
        const std::filesystem::path file = Roots::scenes() / name;
        std::error_code existsEc;
        const bool collides = !name.empty() && std::filesystem::exists(file, existsEc);
        if (!name.empty()) pathLine(file);
        if (collides) {
            ImGui::TextColored(EditorStyle::WARNING, "A scene of this name is there: Overwrite replaces it.");
        }

        DialogChoice choice{collides ? "Overwrite" : "Save"};
        choice.confirmEnabled = !name.empty();
        choice.fieldCommitted = enterCommit;
        const DialogResult r = dialogButtons(m_open, choice);
        if (r == DialogResult::Confirm) ec.session.saveAs(ec.frame, ec.state, file.string());
        endDialog();
    }
    // The user canceled or the write failed, so a change that waits for the save must not run.
    if (wasOpen && !m_open && ec.state.document.commands.isDirty()) ec.state.shell.changes.withdrawSave();
}

} // namespace Vkm::Engine
