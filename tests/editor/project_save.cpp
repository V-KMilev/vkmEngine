// One Save for the scene and the project's settings.

#include <filesystem>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "actions/create_entity.h"
#include "actions/editor_commands.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/scene.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "session/asset/asset_writes.h"
#include "session/world_changes.h"
#include "system/script/module/script_module.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;

int countEntities(const Scene& scene) {
    int count = 0;
    scene.forEachEntity([&](EntityId) { ++count; });
    return count;
}

nlohmann::json projectFile(const fs::path& root) {
    return parseJson(readText(root / Project::FILE));
}

} // namespace

TEST("the work is unsaved while the scene or the project's settings are, a render setting among them") {
    EditorState state;
    Project     edited;
    CHECK(!unsaved(state, edited));

    edited.render.bloom = !edited.render.bloom;
    CHECK(state.project.unsaved(edited));
    CHECK(unsaved(state, edited));

    state.project.saved = edited;
    CHECK(!unsaved(state, edited));

    state.document.commands.markChanged();
    CHECK(!state.project.unsaved(edited));
    CHECK(unsaved(state, edited));
}

TEST("File > Save writes the scene and project.json together, and the work is saved") {
    const fs::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    desk.state.document.path = level;
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.ec.frame.project.tickRate     = 50;
    desk.ec.frame.project.render.bloom = !RenderSettings{}.bloom;
    REQUIRE(unsaved(desk.state, desk.ec.frame.project));

    REQUIRE(runCommand(desk.ec, EditorCommand::Save));
    CHECK(!unsaved(desk.state, desk.ec.frame.project));
    Scene written;
    ResourceManager writtenAssets;
    REQUIRE(SceneSerializer::load(written, writtenAssets, level));
    CHECK(countEntities(written) == 1);
    const nlohmann::json file = projectFile(root);
    CHECK(file["tickRate"] == 50);
    CHECK(file["render"]["bloom"] == !RenderSettings{}.bloom);
}

TEST("a scene and a project.json changed outside the editor are written over by the second save, never the first") {
    const fs::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.fileHash = hashNow(root / Project::FILE);
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    desk.session.saveAs(desk.ec.frame, desk.state, level);
    REQUIRE(!unsaved(desk.state, desk.ec.frame.project));

    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.ec.frame.project.tickRate = 50;
    const std::string scene   = readText(level) + "\n";
    const std::string project = readText(root / Project::FILE) + "\n";
    writeText(level, scene);
    writeText(root / Project::FILE, project);
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(holds(level, scene));
    CHECK(holds(root / Project::FILE, project));
    CHECK(desk.said("level.json changed outside the editor since it was read: save again to write over it"));
    CHECK(desk.said("project.json changed outside the editor since it was read: save again to write over it"));
    CHECK(desk.state.document.commands.isDirty());
    CHECK(desk.state.project.unsaved(desk.ec.frame.project));

    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!unsaved(desk.state, desk.ec.frame.project));
    CHECK(!holds(level, scene));
    CHECK(projectFile(root)["tickRate"] == 50);
}

TEST("quitting asks about the project's settings, and its Save writes them, and a scene's open throws none away, so does not ask") {
    const fs::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    Pointer pointer;
    std::string words;
    const auto frame = [&] {
        desk.state.shell.changes.resolve(desk.ec, module);
        pointer.frame([&] {
            ImGui::LogToBuffer();
            desk.drawDialogs();
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        desk.ec.frame.sceneChange.update(desk.ec.frame);
    };
    desk.ec.frame.project.tickRate = 50;

    desk.state.shell.changes.request(WorldChange::New);
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    CHECK(desk.state.project.unsaved(desk.ec.frame.project));

    desk.state.shell.changes.request(WorldChange::Quit);
    frame();
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::Quit);
    CHECK(words.find("The project's settings have unsaved changes.") != std::string::npos);
    CHECK(words.find(Project::FILE) != std::string::npos);
    CHECK(!desk.ec.frame.ending);

    pointer.key(ImGuiKey_Enter, true);
    frame();
    pointer.key(ImGuiKey_Enter, false);
    frame();
    CHECK(desk.ec.frame.ending);
    CHECK(!desk.state.project.unsaved(desk.ec.frame.project));
    CHECK(projectFile(root)["tickRate"] == 50);
}

TEST("Don't Save gives the project's settings up with the editor, and a project.json that will not take them keeps the editor open") {
    const fs::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    Pointer pointer;
    const auto frame = [&] {
        desk.state.shell.changes.resolve(desk.ec, module);
        pointer.frame([&] { desk.drawDialogs(); });
    };
    desk.ec.frame.project.tickRate = 50;

    writeText(root / Project::FILE, "{ broken");
    desk.state.shell.changes.request(WorldChange::Quit);
    frame();
    desk.state.shell.changes.save();
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    CHECK(!desk.ec.frame.ending);
    CHECK(desk.said("Could not write project.json"));
    CHECK(desk.state.project.unsaved(desk.ec.frame.project));
    CHECK(readText(root / Project::FILE) == "{ broken");

    desk.state.shell.changes.request(WorldChange::Quit);
    frame();
    desk.state.shell.changes.discard();
    frame();
    CHECK(desk.ec.frame.ending);
    CHECK(readText(root / Project::FILE) == "{ broken");
}
