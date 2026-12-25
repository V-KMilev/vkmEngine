#include "chrome/dialog/new_project_dialog.h"

#include <cfloat>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <imgui.h>

#include "editor_state.h"
#include "io/project/roots.h"
#include "session/project/project_controller.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

// Empty while the parent or the name is missing.
std::filesystem::path projectFolder(const std::string& parent, const std::string& typed) {
    const std::string name = Roots::fileNameOf(typed);
    if (parent.empty() || name.empty()) return {};
    return std::filesystem::path(parent) / name;
}

// `vkm new` makes a project where nothing is yet, or in an empty folder.
bool isFree(const std::filesystem::path& folder) {
    std::error_code ec;
    if (!std::filesystem::exists(folder, ec)) return true;
    return std::filesystem::is_directory(folder, ec) && std::filesystem::is_empty(folder, ec);
}

} // namespace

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

    const std::filesystem::path dest = projectFolder(m_parentBuffer, m_nameBuffer);
    const bool taken = !isFree(dest);
    if (!dest.empty()) pathLine(dest);
    if (taken) {
        ImGui::TextColored(EditorStyle::WARNING, "A folder of this name is there, and not empty: choose another name.");
    }

    DialogChoice choice{"Create"};
    choice.confirmEnabled = !dest.empty() && !taken;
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
