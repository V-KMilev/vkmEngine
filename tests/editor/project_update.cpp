// Opening a project made for another engine release.

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "chrome/dialog/update_project_dialog.h"
#include "core/frame/arrival/scene_change.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "session/project/project_controller.h"
#include "system/script/module/script_module.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;

using OpenKind = ProjectController::OpenKind;

} // namespace

TEST("a project made for another release is asked about however it is opened, and the one open stays as it was") {
    const fs::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Current"})");
    ScriptModule module;
    Bench bench;
    Desk& desk = bench.desk;
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), OpenKind::Requested));
    desk.ec.frame.sceneChange.update(desk.ec.frame);
    const size_t entities = desk.scene().entityCount();

    const fs::path old = root.parent_path() / "old_game";
    fs::create_directories(old / Roots::Folder::scenes);
    writeText(old / Project::FILE, R"({"name": "Old Game", "engineVersion": "0.0.1"})");
    // Open Project, Open Recent and the start screen open it as Requested, and `vkm edit` as Startup.
    for (const OpenKind kind : {OpenKind::Requested, OpenKind::Startup}) {
        CHECK(!ProjectController::open(desk.ec, module, (old / Roots::Folder::scenes).string(), kind));
        const std::optional<ProjectToUpdate> asked = desk.state.shell.requests.consume<ProjectToUpdate>();
        REQUIRE(asked.has_value());
        CHECK(asked->root == findProjectRoot(old).string());
        CHECK(asked->name == "Old Game");
        CHECK(asked->engineVersion == "0.0.1");
    }
    CHECK(Roots::projectRoot() == findProjectRoot(root));
    CHECK(desk.ec.frame.project.name == "Current");
    CHECK(desk.scene().entityCount() == entities);
}

TEST("Update and Open asks vkm to move the project to this engine, and to open it once that succeeded") {
    const std::string old = (openProject().parent_path() / "old_game").string();
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    UpdateProjectDialog dialog;
    const auto frame = [&] { pointer.frame([&] { dialog.draw(desk.state); }); };

    desk.state.shell.requests.post(ProjectToUpdate{old, "Old Game", "0.0.1"});
    frame();
    frame();
    frame();
    REQUIRE(!desk.state.shell.requests.consume<VkmRun>().has_value());
    pointer.key(ImGuiKey_Enter, true);
    frame();
    pointer.key(ImGuiKey_Enter, false);
    frame();

    const std::optional<VkmRun> run = desk.state.shell.requests.consume<VkmRun>();
    REQUIRE(run.has_value());
    CHECK(run->words == std::vector<std::string>{"update", old});
    CHECK(run->opens == old);
}
