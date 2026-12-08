#include "chrome/dialog/recover_scene_dialog.h"

#include <filesystem>
#include <optional>
#include <string>

#include <imgui.h>

#include "editor_state.h"
#include "session/scene_session.h"
#include "ui/editor_context.h"
#include "ui/editor_dialogs.h"

namespace Vkm::Engine {

void RecoverSceneDialog::draw(EditorContext& ec) {
    std::optional<std::string>& offer = ec.state.project.recoveryOffer;
    bool wantOpen = offer.has_value();
    if (beginDialog("Recover Unsaved Changes", wantOpen)) {
        const std::string shown = offer->empty()
            ? std::string("an untitled scene")
            : std::filesystem::path(*offer).filename().string();
        ImGui::Text("The editor closed without saving %s.", shown.c_str());
        ImGui::TextDisabled("A copy of its unsaved changes was kept: what was saved since is not in it.");
        ImGui::TextDisabled("Cancel keeps it, saved or not, and it is offered again.");
        switch (dialogButtons(wantOpen, {"Recover", "Discard"})) {
            case DialogResult::Confirm: ec.state.shell.changes.request(WorldChange::Recover, *offer); break;
            case DialogResult::Alt:     ec.session.discardRecovery(*offer); break;
            case DialogResult::Cancel:
            case DialogResult::None:    break;
        }
        endDialog();
    }
    if (!wantOpen) offer.reset();
}

} // namespace Vkm::Engine
