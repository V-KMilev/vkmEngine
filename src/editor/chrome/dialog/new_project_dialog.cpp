#include "chrome/dialog/new_project_dialog.h"

#include <cfloat>
#include <cstdio>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <imgui.h>

#include "editor_state.h"
#include "session/project/project_controller.h"
#include "ui/editor_dialogs.h"

namespace Vkm::Engine {

void NewProjectDialog::draw(EditorState& state) {
    if (const std::optional<NewProject> asked = state.shell.requests.consume<NewProject>()) {
        m_open   = true;
        m_source = asked->from;
        // A copy of an example is named like the example. Any other project has no name yet.
        const std::string name   = m_source.filename().string();
        const std::string parent = ProjectController::projectsFolder(state.person.recentProjects).string();
        std::snprintf(m_nameBuffer, sizeof(m_nameBuffer), "%s", name.c_str());
        std::snprintf(m_parentBuffer, sizeof(m_parentBuffer), "%s", parent.c_str());
    }
    if (!beginDialog("New Project", m_open)) return;

    ImGui::TextUnformatted("A project is a directory: its scenes, its assets, and the code that plays them.");
    if (!m_source.empty()) {
        ImGui::Text("A copy of %s, yours to change.", m_source.filename().string().c_str());
    }
    ImGui::Spacing();

    dialogLabel("Name");
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool entered = ImGui::InputText(
        "##NewProjectName",
        m_nameBuffer,
        sizeof(m_nameBuffer),
        ImGuiInputTextFlags_EnterReturnsTrue
    );

    dialogLabel("In");
    // Before the first project, the folder of the user's projects may not exist.
    std::error_code ec;
    const std::filesystem::path projects = ProjectController::projectsFolder(state.person.recentProjects);
    m_browser.folderRow(
        "##NewProjectParent",
        m_parentBuffer,
        sizeof(m_parentBuffer),
        "Pick a Folder",
        std::filesystem::is_directory(projects, ec) ? projects : projects.parent_path()
    );

    const std::string name   = m_nameBuffer;
    const std::string parent = m_parentBuffer;
    const bool named = !name.empty() && name.find_first_of("/\\") == std::string::npos;
    const std::filesystem::path dest = named && !parent.empty()
        ? std::filesystem::path(parent) / name : std::filesystem::path{};

    if (!dest.empty()) pathLine(dest);

    DialogChoice choice{"Create"};
    choice.confirmEnabled = named && !parent.empty();
    choice.fieldCommitted = entered;
    const DialogResult r = dialogButtons(m_open, choice);
    if (r == DialogResult::Confirm) {
        std::vector<std::string> words = {"new", dest.string()};
        if (!m_source.empty()) words.insert(words.end(), {"-t", m_source.string()});
        state.shell.requests.post(VkmRun{std::move(words), dest.string(), {}});
    }
    endDialog();
}

} // namespace Vkm::Engine
