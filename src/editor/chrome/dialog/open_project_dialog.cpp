#include "chrome/dialog/open_project_dialog.h"

#include <filesystem>
#include <string>
#include <system_error>

#include <imgui.h>

#include "editor_state.h"
#include "io/project/project.h"
#include "session/project/project_controller.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

void OpenProjectDialog::draw(EditorState& state) {
    if (state.shell.requests.consume(Request::OpenProject)) {
        m_open          = true;
        m_pathBuffer[0] = '\0';
    }
    if (!beginDialog("Open Project", m_open)) return;

    ImGui::TextUnformatted("A project is a directory with a project.json in it.");
    ImGui::Spacing();

    dialogLabel("Path");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    // Before the first project, the folder of the user's projects may not exist.
    std::error_code ec;
    const std::filesystem::path projects = ProjectController::projectsFolder(state.person.recentProjects);
    const bool entered = m_browser.folderRow(
        "##ProjectPath",
        m_pathBuffer,
        sizeof(m_pathBuffer),
        "Find a Project",
        std::filesystem::is_directory(projects, ec) ? projects : projects.parent_path()
    );

    const std::string typed   = m_pathBuffer;
    const bool typedIsProject = !typed.empty() && !findProjectRoot(typed).empty();
    if (!typed.empty() && !typedIsProject) {
        ImGui::TextColored(EditorStyle::WARNING, "No project.json here");
    }

    DialogChoice choice{"Open"};
    choice.confirmEnabled = typedIsProject;
    choice.fieldCommitted = entered;
    const DialogResult r = dialogButtons(m_open, choice);
    endDialog();

    if (r == DialogResult::Confirm) {
        state.shell.changes.request(WorldChange::OpenProject, typed);
    }
}

} // namespace Vkm::Engine
