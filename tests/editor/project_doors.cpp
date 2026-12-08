// The editor's ways into a project, and Package Game's form.

#include <filesystem>
#include <functional>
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

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;

bool inside(const fs::path& path, const fs::path& folder) {
    const fs::path relative = path.lexically_normal().lexically_relative(folder.lexically_normal());
    return !relative.empty() && *relative.begin() != "..";
}

// The test's scratch folder may be inside the engine's tree, and a project there counts as the engine's own.
fs::path personsProject() {
    return fs::temp_directory_path() / "games" / "harbor";
}

bool doneAfterUpdate(
    BuildController& build,
    EditorState& state,
    const fs::path& module,
    const std::function<bool()>& done
) {
    build.update(state, module);
    return done();
}

} // namespace

TEST("a person's projects are where the last one opened is, never in the engine's own folder, else in the engine's Projects folder") {
    const fs::path stress = testProjects() / "stress";
    const fs::path mine   = personsProject();
    REQUIRE(!inside(mine, engineDir()));

    const fs::path last = ProjectController::projectsFolder({stress.string(), mine.string()});
    CHECK(last == mine.parent_path());

    // When only the engine's own projects were opened, or none, projects go to the folder made for them.
    const fs::path made = ProjectController::projectsFolder({stress.string()});
    CHECK(made == ProjectController::projectsFolder({}));
    CHECK(made.filename() == std::string(VKM_ENGINE_NAME) + " Projects");
    CHECK(!inside(made, engineDir()));
}

TEST("New Project makes the game in the folder the person's projects are, not beside the engine") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    const fs::path mine = personsProject();
    REQUIRE(!inside(mine, engineDir()));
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

TEST("File > Open Recent names each project as its project.json does, not by its folder") {
    const fs::path root = openProject("harbor_folder");
    writeText(root / Project::FILE, R"({"name": "Harbor"})");
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open          = true;
    desk.state.person.recentProjects = {root.string()};
    Pointer pointer;
    EditorMenuBar bar;
    BuildController build;
    const auto frame = [&](const auto& after) {
        pointer.frame([&] {
            ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
            bar.draw(desk.ec, build);
            if (ImGui::BeginMenuBar()) {
                after();
                ImGui::EndMenuBar();
            }
            ImGui::End();
        });
    };

    ImGuiID file = 0;
    frame([&] { file = ImGui::GetID("File"); });
    ImGui::ActivateItemByID(file);
    frame([] {});
    ImGuiID recent = 0;
    frame([&] {
        if (!ImGui::BeginMenu("File")) return;
        recent = ImGui::GetID("Open Recent##project");
        ImGui::EndMenu();
    });
    REQUIRE(recent != 0);
    ImGui::ActivateItemByID(recent);
    frame([] {});
    std::string shown;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
        bar.draw(desk.ec, build);
        ImGui::End();
        shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    CHECK(shown.find("Harbor") != std::string::npos);
    CHECK(shown.find("harbor_folder") == std::string::npos);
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

TEST("a project opened while another vkm run goes is built once that run ends") {
    const fs::path root = openProject();
    writeText(root / "CMakeLists.txt", "");
    REQUIRE(!Roots::vkmTool().empty());
    const fs::path module = Roots::bin() / "not_built_yet";
    EditorState state;
    BuildController build;
    state.shell.requests.post(VkmRun{{"--help"}, {}, {}});
    state.project.open = true;
    build.update(state, module);
    REQUIRE(build.runs() == 1);
    WAIT_FOR(doneAfterUpdate(build, state, module, [&] { return build.command().rfind("vkm build", 0) == 0; }));
    CHECK(build.runs() == 2);

    // Stop holds no frame while the run ends, and no run starts until it has.
    using Status = BuildController::Status;
    REQUIRE(build.status() == Status::Running);
    build.stop();
    CHECK(build.status() == Status::Stopping);
    state.shell.requests.post(VkmRun{{"--help"}, {}, {}});
    build.update(state, module);
    CHECK(build.runs() == 2);
    WAIT_FOR(doneAfterUpdate(build, state, module, [&] { return build.status() != Status::Stopping; }));
    CHECK(build.status() == Status::Stopped);
    CHECK(build.lines().back() == "Stopped.");
}

TEST("a project a vkm run made is opened once the change waiting before it is done with, not dropped") {
    const fs::path root = openProject();
    REQUIRE(!Roots::vkmTool().empty());
    EditorState state;
    BuildController build;
    WorldChanges& changes = state.shell.changes;
    // One change waits at its prompt when the run ends.
    changes.request(WorldChange::New);
    state.shell.requests.post(VkmRun{{"--help"}, root.string(), {}});
    build.update(state, {});
    const auto ended = [&] { return build.status() != BuildController::Status::Running; };
    WAIT_FOR(doneAfterUpdate(build, state, {}, ended));
    REQUIRE(build.status() == BuildController::Status::Succeeded);
    build.update(state, {});
    CHECK(changes.pending() == WorldChange::New);

    changes.cancel();
    CHECK(changes.pending() == WorldChange::OpenProject);
    // It was asked for only once.
    changes.cancel();
    build.update(state, {});
    CHECK(changes.pending() == WorldChange::None);
}

TEST("a vkm run that succeeds says what its ask had it say") {
    openProject();
    REQUIRE(!Roots::vkmTool().empty());
    EditorState state;
    BuildController build;
    state.shell.requests.post(VkmRun{{"--help"}, {}, "Packaged into dist/Harbor"});
    build.update(state, {});
    const auto ended = [&] { return build.status() != BuildController::Status::Running; };
    WAIT_FOR(doneAfterUpdate(build, state, {}, ended));
    REQUIRE(build.status() == BuildController::Status::Succeeded);
    bool said = false;
    for (const Toast& toast : state.shell.toasts.shown()) {
        said = said || toast.message.rfind("Packaged into dist/Harbor", 0) == 0;
    }
    CHECK(said);
}
