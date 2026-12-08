#include "chrome/dialog/package_game_dialog.h"

#include <string>
#include <utility>
#include <vector>

#include <imgui.h>

#include "editor_state.h"
#include "io/project/roots.h"
#include "ui/editor_dialogs.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"

namespace Vkm::Engine {

void PackageGameDialog::draw(EditorState& state, const Project& edited) {
    if (state.shell.requests.consume(Request::PackageGame)) m_open = true;
    if (!beginDialog("Package Game", m_open)) return;

    ImGui::TextUnformatted(
        "The game as a player gets it, in a folder of its own: its executable, the engine it runs on "
        "and what it plays."
    );
    ImGui::Spacing();
    checkbox("With the dedicated server, for a multiplayer game", &m_server);
    checkbox("As one archive too, to hand out", &m_archive);
    if (unsaved(state, edited)) {
        cardNote(Note::Warning, "Made from what is saved: File > Save puts your changes in it.");
    }
    ImGui::Spacing();

    if (dialogButtons(m_open, {"Package"}) == DialogResult::Confirm) {
        std::vector<std::string> words = {"package", Roots::projectRoot().string()};
        if (m_server) words.push_back("--server");
        if (m_archive) words.push_back("--archive");
        state.shell.requests.post(VkmRun{std::move(words), {}, "Packaged into"});
    }
    endDialog();
}

} // namespace Vkm::Engine
