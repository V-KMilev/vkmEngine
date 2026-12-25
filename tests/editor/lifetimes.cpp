// How long each part of the editor's state lives: with the world, the project or the person.

#include <chrono>
#include <filesystem>
#include <string>

#include <imgui.h>

#include "actions/create_entity.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/hierarchy_operations.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "panels/hierarchy_panel.h"
#include "session/project/project_controller.h"
#include "session/project/reload_watcher.h"
#include "session/world_changes.h"
#include "system/script/module/script_module.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Engine::EditorActions;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;

constexpr ProjectController::OpenKind Requested = ProjectController::OpenKind::Requested;

// The cube first, so both files give it the same id.
std::string nestedScene(const fs::path& root, const char* name) {
    Bench maker;
    Desk& desk = maker.desk;
    const EntityId parent = createEntity(desk.ec, EntityKind::Cube);
    const EntityId child  = createEntity(desk.ec, EntityKind::Sphere);
    HierarchyOperations::setParent(desk.scene(), child, parent);
    const std::string file = (root / Roots::Folder::scenes / name).string();
    REQUIRE(SceneSerializer::save(desk.scene(), desk.resources(), file));
    return file;
}

} // namespace

TEST("a row the Hierarchy held open in one world is shut in the next, whose entity in that slot is another") {
    const fs::path root = openProject();
    const std::string first  = nestedScene(root, "first.json");
    const std::string second = nestedScene(root, "second.json");
    Pointer pointer;
    Bench bench;
    Desk& desk = bench.desk;
    HierarchyPanel panel;
    desk.open(first);

    // Selecting the sphere opens the cube's row, which the Document holds.
    EntityId sphere;
    desk.scene().forEach<Hierarchy>([&](EntityId id, const Hierarchy& node) {
        if (node.parent()) sphere = id;
    });
    REQUIRE(sphere);
    desk.state.document.selection.select(sphere);
    pointer.frame([&] { panel.draw(desk.ec); });
    const EntityId cube = desk.scene().get<Hierarchy>(sphere).parent();
    REQUIRE(desk.state.document.openRows.count(cube.slot()) == 1);
    desk.state.document.selection.clear();
    pointer.frame([&] { panel.draw(desk.ec); });

    // The next world's cube has the same slot, but the open rows went with their world.
    desk.open(second);
    pointer.frame([&] { panel.draw(desk.ec); });
    CHECK(desk.state.document.openRows.empty());
}

TEST("which panels show and the tool in hand are the person's: another project opens with them as they were left") {
    const fs::path first  = openProject("first");
    const fs::path second = openProject("second");
    writeText(first / Project::FILE, R"({"name": "First"})");
    writeText(second / Project::FILE, R"({"name": "Second"})");
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, first.string(), Requested));
    desk.state.person.panels.showTerrain   = true;
    desk.state.person.panels.showHierarchy = false;
    desk.state.person.tool                 = EditorTool::Rotate;
    desk.state.project.gizmos.hidden       = {DebugCategory::Colliders};

    REQUIRE(ProjectController::open(desk.ec, module, second.string(), Requested));
    CHECK(desk.state.person.panels.showTerrain);
    CHECK(!desk.state.person.panels.showHierarchy);
    CHECK(desk.state.person.tool == EditorTool::Rotate);
    // View > Show is kept for each project, for this person.
    CHECK(desk.state.project.gizmos.hidden.empty());
    REQUIRE(ProjectController::open(desk.ec, module, first.string(), Requested));
    CHECK(isIn(desk.state.project.gizmos.hidden, DebugCategory::Colliders));
}

TEST("a build landing while another world change waits has its turn after it, and is asked for once") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    createEntity(desk.ec, EntityKind::Cube);
    ScriptModule module;
    REQUIRE(module.load(Roots::gameplayModule(), &desk.ec.frame.events) == ModuleLoad::Missing);
    const fs::path stamp = ReloadWatcher::stampOf(Roots::gameplayModule());
    writeText(stamp, "");
    ReloadWatcher watcher(module);
    watcher.update(desk.ec);

    // The scene is unsaved, so a new scene waits on its prompt. The build lands meanwhile.
    desk.state.shell.changes.request(WorldChange::New);
    desk.state.shell.changes.resolve(desk.ec, module);
    REQUIRE(desk.state.shell.changes.waitsOnPrompt(desk.state, desk.ec.frame.project));
    fs::last_write_time(stamp, fs::last_write_time(stamp) + std::chrono::seconds(10));
    watcher.update(desk.ec);
    CHECK(desk.state.shell.changes.pending() == WorldChange::New);

    // The new scene is canceled, and the reload runs.
    desk.state.shell.changes.cancel();
    const int tried = countInLog("the module still does not load");
    CHECK(desk.state.shell.changes.pending() == WorldChange::ReloadCode);
    desk.state.shell.changes.resolve(desk.ec, module);
    CHECK(countInLog("the module still does not load") != tried);
    watcher.update(desk.ec);
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
}
