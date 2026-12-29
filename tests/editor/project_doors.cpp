// The editor's ways into a project, and Package Game's form.

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "chrome/dialog/new_project_dialog.h"
#include "chrome/dialog/package_game_dialog.h"
#include "chrome/editor_menu_bar.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "session/project/build_controller.h"
#include "session/project/project_controller.h"
#include "session/world_changes.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;

// Not in the scratch folder, which may be inside the engine's tree, where a project counts as the engine's own. Nothing makes this folder, so every name in it is free.
fs::path personsProject() {
    return fs::temp_directory_path() / scratch().filename() / "harbor";
}

} // namespace

TEST("a person's projects are where the last one opened is, never in the engine's own folder, else in the engine's Projects folder") {
    const fs::path stress = testProjects() / "stress";
    const fs::path mine   = personsProject();
    REQUIRE(Roots::below(mine, engineDir()).empty());

    const fs::path last = ProjectController::projectsFolder({stress.string(), mine.string()});
    CHECK(last == mine.parent_path());

    // When only the engine's own projects were opened, or none, projects go to the folder made for them.
    const fs::path made = ProjectController::projectsFolder({stress.string()});
    CHECK(made == ProjectController::projectsFolder({}));
    CHECK(made.filename() == std::string(VKM_ENGINE_NAME) + " Projects");
    CHECK(Roots::below(made, engineDir()).empty());
}

TEST("New Project makes the game in the folder the person's projects are, not beside the engine") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path mine = personsProject();
    REQUIRE(Roots::below(mine, engineDir()).empty());
    desk.state.person.recentProjects = {mine.string()};
    Pointer pointer;
    NewProjectDialog dialog;
    const auto frame = [&] { pointer.frame([&] { dialog.draw(desk.state); }); };

    desk.state.shell.requests.post(NewProject{});
    frame();
    frame();
    frame();
    ImGui::GetIO().AddInputCharactersUTF8("dock");
    frame();
    pointer.key(ImGuiKey_Enter, true);
    frame();
    pointer.key(ImGuiKey_Enter, false);
    frame();
    const std::optional<VkmRun> made = desk.state.shell.requests.consume<VkmRun>();
    REQUIRE(made);
    REQUIRE(made->words.size() > 1);
    CHECK(fs::path(made->words[1]) == mine.parent_path() / "dock");
}

TEST("Package Game's form asks vkm package with what is ticked, says a package is made from what is saved, and leaves where to vkm, whose last line its toast names") {
    const fs::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.ec.frame.project.name    = "Harbor";
    desk.ec.frame.project.version = "1.2.0";
    desk.state.project.saved      = desk.ec.frame.project;
    desk.ec.frame.project.tickRate += 1;
    Pointer pointer;
    PackageGameDialog dialog;
    std::string words;
    const auto frame = [&] {
        pointer.frame([&] {
            ImGui::LogToBuffer();
            dialog.draw(desk.state, desk.ec.frame.project);
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
    };

    desk.state.shell.requests.post(Request::PackageGame);
    frame();
    frame();
    CHECK(words.find("Made from what is saved") != std::string::npos);
    // vkm chooses the folder and prints it. tests/cli's new_project checks the printed path.
    CHECK(words.find(desk.ec.frame.project.name + "-" + desk.ec.frame.project.version) == std::string::npos);

    ImGuiID archive = 0;
    pointer.frame([&] {
        dialog.draw(desk.state, desk.ec.frame.project);
        if (!ImGui::BeginPopupModal("Package Game")) return;
        archive = ImGui::GetID("As one archive too, to hand out");
        ImGui::EndPopup();
    });
    REQUIRE(archive != 0);
    ImGui::ActivateItemByID(archive);
    frame();
    pointer.key(ImGuiKey_Enter, true);
    frame();
    pointer.key(ImGuiKey_Enter, false);
    frame();
    const std::optional<VkmRun> run = desk.state.shell.requests.consume<VkmRun>();
    REQUIRE(run);
    CHECK(run->words == std::vector<std::string>{"package", root.string(), "--archive"});
    CHECK(run->done == "Packaged into");
}
