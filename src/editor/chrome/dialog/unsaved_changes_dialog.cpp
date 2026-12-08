#include "chrome/dialog/unsaved_changes_dialog.h"

#include <string>

#include <imgui.h>

#include "core/frame_context.h"
#include "editor_state.h"
#include "ui/editor_context.h"
#include "session/scene_session.h"
#include "ui/editor_dialogs.h"

namespace Vkm::Engine {

void UnsavedChangesDialog::draw(EditorContext& ec) {
    WorldChanges& changes = ec.state.shell.changes;
    const auto waits = [&] { return changes.waitsOnPrompt(ec.state, ec.frame.project); };
    bool wantOpen = waits();
    if (beginDialog("Unsaved Changes", wantOpen)) {
        // What Save writes and Don't Save loses: the scene, the project's settings, or both.
        const bool project = changes.losesProject(ec.state, ec.frame.project);
        const bool scene   = changes.losesScene(ec.state);
        if (!project)   ImGui::TextUnformatted("This scene has unsaved changes.");
        else if (scene) ImGui::TextUnformatted("This scene and the project's settings have unsaved changes.");
        else            ImGui::TextUnformatted("The project's settings have unsaved changes.");
        ImGui::Spacing();
        const std::string& path = ec.state.document.path;
        if (scene && path.empty()) ImGui::TextDisabled("(untitled scene)");
        else if (scene)            pathLine(path);
        if (project)               pathLine("project.json");

        switch (dialogButtons(wantOpen, {"Save", "Don't Save"})) {
            case DialogResult::Confirm: changes.save(); break;
            case DialogResult::Alt:     changes.discard(); break;
            case DialogResult::Cancel:
            case DialogResult::None:    break;
        }
        endDialog();
    }
    // Cancel, or closed without an answer. Only the first change is dropped, because the one behind it may need this prompt too.
    if (!wantOpen && waits()) changes.cancel();
}

} // namespace Vkm::Engine
