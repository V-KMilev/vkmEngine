#include "chrome/dialog/save_scene_as_dialog.h"

#include <cfloat>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

#include <imgui.h>

#include "base/free_name.h"
#include "editor_state.h"
#include "io/project/roots.h"
#include "io/scene/scene_file.h"
#include "session/scene_session.h"
#include "ui/editor_context.h"
#include "ui/editor_dialogs.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

constexpr const char* UNTITLED = "scene";  ///< What is offered for a scene that was never saved, without the extension.

// The open scene's own name, in the folder where it lies, with a number when it is taken.
std::string freeNameFor(const std::string& open) {
    std::filesystem::path own = Roots::below(open, Roots::scenes());
    const std::string wanted  = own.empty() ? UNTITLED : own.replace_extension().generic_string();
    const auto taken = [](const std::string& name) {
        std::error_code ec;
        return std::filesystem::exists(Roots::scenes() / (name + SCENE_EXTENSION), ec);
    };
    return firstFreeName(wanted, taken) + SCENE_EXTENSION;
}

// The file that a typed name or path means, from the folder of scenes. It gets a scene's extension when that is missing: the Open Scene picker lists no other file.
std::filesystem::path sceneOf(const std::string& typed) {
    std::filesystem::path scene = Roots::pathOf(typed);
    if (!scene.empty() && scene.extension() != SCENE_EXTENSION) scene += SCENE_EXTENSION;
    return scene;
}

} // namespace

void SaveSceneAsDialog::draw(EditorContext& ec) {
    if (ec.state.shell.requests.consume(Request::SaveSceneAs)) {
        m_open = true;
        std::snprintf(m_name, sizeof(m_name), "%s", freeNameFor(ec.state.document.path).c_str());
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

        const std::filesystem::path scene = sceneOf(m_name);
        const std::filesystem::path file  = Roots::scenes() / scene;
        std::error_code existsEc;
        const bool collides = !scene.empty() && std::filesystem::exists(file, existsEc);
        if (!scene.empty()) pathLine(file);
        if (collides) {
            ImGui::TextColored(EditorStyle::WARNING, "A scene of this name is there: Overwrite replaces it.");
        }

        DialogChoice choice{collides ? "Overwrite" : "Save"};
        choice.confirmEnabled = !scene.empty();
        choice.fieldCommitted = enterCommit;
        const DialogResult r = dialogButtons(m_open, choice);
        if (r == DialogResult::Confirm) ec.session.saveAs(ec.frame, ec.state, file.string());
        endDialog();
    }
    // The user canceled or the write failed, so a change that waits for the save must not run.
    if (wasOpen && !m_open && ec.state.document.commands.isDirty()) ec.state.shell.changes.withdrawSave();
}

} // namespace Vkm::Engine
