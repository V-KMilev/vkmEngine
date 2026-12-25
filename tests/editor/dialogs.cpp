// The editor's dialogs as a person uses them, through ImGui without a window.

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "actions/create_entity.h"
#include "chrome/dialog/new_project_dialog.h"
#include "core/frame/arrival/scene_change.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "session/project/project_controller.h"
#include "session/world_changes.h"
#include "session/scene_session.h"
#include "system/script/module/script_module.h"
#include "ui/editor_dialogs.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

float widthOf(const char* title) {
    const ImGuiWindow* window = ImGui::FindWindowByName(title);
    return window && window->Active ? window->Size.x : 0.0f;
}

void drawOne(const char* title, bool& asked) {
    if (!beginDialog(title, asked)) return;
    dialogButtons(asked, {"Go On"});
    endDialog();
}

// ImGui hides a popup in the frame it opens.
bool shows(const char* title) {
    const ImGuiWindow* window = ImGui::FindWindowByName(title);
    return window && window->Active && !window->Hidden;
}

} // namespace

TEST("the key pressed in the frame a waiting dialog opens does not answer it") {
    Pointer pointer;
    bool first  = true;
    bool second = true;
    const auto both = [&] {
        drawOne("First", first);
        drawOne("Second", second);
    };
    for (int i = 0; i < 4; ++i) pointer.frame(both);
    REQUIRE(shows("First"));

    first = false;
    pointer.key(ImGuiKey_Enter, true);
    pointer.frame(both);
    pointer.key(ImGuiKey_Enter, false);
    CHECK(second);
    for (int i = 0; i < 4; ++i) pointer.frame(both);
    CHECK(shows("Second"));

    pointer.key(ImGuiKey_Enter, true);
    pointer.frame(both);
    CHECK(!second);
}

TEST("a quit asked over an open Save Scene As waits for it: canceled it brings the quit's prompt, and saved it quits") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, "{ \"name\": \"Test\" }");
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    Pointer pointer;
    WorldChanges& changes = desk.state.shell.changes;
    const auto frame = [&] {
        changes.resolve(desk.ec, module);
        pointer.frame([&] { desk.drawDialogs(); });
    };
    const auto press = [&](ImGuiKey key) {
        pointer.key(key, true);
        frame();
        pointer.key(key, false);
        for (int i = 0; i < 3; ++i) frame();
    };
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);

    // The prompt's Save asks for the name of the untitled scene.
    changes.request(WorldChange::New);
    for (int i = 0; i < 3; ++i) frame();
    press(ImGuiKey_Enter);
    REQUIRE(shows("Save Scene As"));
    changes.request(WorldChange::Quit);
    for (int i = 0; i < 3; ++i) frame();
    CHECK(shows("Save Scene As"));
    CHECK(!shows("Unsaved Changes"));

    press(ImGuiKey_Escape);
    CHECK(!shows("Save Scene As"));
    CHECK(shows("Unsaved Changes"));
    CHECK(changes.pending() == WorldChange::Quit);
    CHECK(!desk.ec.frame.ending);

    // No prompt opened over the Save As.
    changes.cancel();
    frame();
    desk.session.requestSaveAs(desk.state);
    for (int i = 0; i < 3; ++i) frame();
    REQUIRE(shows("Save Scene As"));
    changes.request(WorldChange::Quit);
    press(ImGuiKey_Enter);
    CHECK(desk.state.document.path == (root / Roots::Folder::scenes / "scene.json").string());
    CHECK(desk.ec.frame.ending);
}

TEST("what stands open of a project, or was requested and not drawn yet, goes with it: no answer to it reaches the next") {
    const auto projectOf = [](const char* name) {
        const std::filesystem::path root = openProject(name);
        writeText(root / Project::FILE, "{ \"name\": \"" + std::string(name) + "\" }");
        return root;
    };
    const std::filesystem::path two = projectOf("two");
    const std::filesystem::path one = projectOf("one");
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    Pointer pointer;
    Requests& requests = desk.state.shell.requests;
    const auto frames = [&](int count) {
        for (int i = 0; i < count; ++i) {
            desk.state.shell.changes.resolve(desk.ec, module);
            pointer.frame([&] { desk.drawDialogs(); });
            desk.ec.frame.sceneChange.update(desk.ec.frame);
        }
    };
    const auto open = [&](const std::filesystem::path& root) {
        desk.state.shell.changes.request(WorldChange::OpenProject, root.string());
        frames(4);
        REQUIRE(std::filesystem::equivalent(Roots::projectRoot(), root));
    };
    REQUIRE(ProjectController::open(desk.ec, module, one.string(), ProjectController::OpenKind::Requested));
    frames(1);

    requests.post(Request::SaveSceneAs);
    frames(3);
    REQUIRE(shows("Save Scene As"));
    requests.post(AssetToEdit{AssetType::Material, {}});
    const std::weak_ptr<ProjectWindows> left = desk.state.project.windows;
    open(two);
    CHECK(!ImGui::GetTopMostPopupModal());
    CHECK(left.expired());
    CHECK(!requests.consume<AssetToEdit>());
    pointer.key(ImGuiKey_Enter, true);
    frames(1);
    pointer.key(ImGuiKey_Enter, false);
    frames(3);
    CHECK(std::filesystem::is_empty(two / Roots::Folder::scenes));

    requests.post(Request::OpenScene);
    frames(3);
    REQUIRE(shows("Open Scene"));
    open(one);
    CHECK(!ImGui::GetTopMostPopupModal());
}

TEST("Save Scene As offers a name that no scene has, after the open scene's own, so Enter writes over none") {
    const std::filesystem::path root   = openProject();
    const std::filesystem::path scenes = root / Roots::Folder::scenes;
    writeText(scenes / "scene.json", "another scene");
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    const auto takeTheOffer = [&] {
        desk.state.shell.requests.post(Request::SaveSceneAs);
        for (int i = 0; i < 3; ++i) pointer.frame([&] { desk.drawDialogs(); });
        pointer.key(ImGuiKey_Enter, true);
        pointer.frame([&] { desk.drawDialogs(); });
        pointer.key(ImGuiKey_Enter, false);
        for (int i = 0; i < 2; ++i) pointer.frame([&] { desk.drawDialogs(); });
        return std::filesystem::path(desk.state.document.path);
    };
    CHECK(takeTheOffer() == scenes / "scene (2).json");
    CHECK(holds(scenes / "scene.json", "another scene"));

    desk.session.saveAs(desk.ec.frame, desk.state, (scenes / "levels" / "yard.json").string());
    CHECK(takeTheOffer() == scenes / "levels" / "yard (2).json");
}

TEST("Save Scene As names a file that both Windows and Linux take, in the folder that is typed with it") {
    const std::filesystem::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    desk.state.shell.requests.post(Request::SaveSceneAs);
    for (int i = 0; i < 3; ++i) pointer.frame([&] { desk.drawDialogs(); });
    // The field stands selected whole, so what is typed replaces it.
    ImGui::GetIO().AddInputCharactersUTF8("levels/Level 1: The Yard");
    pointer.frame([&] { desk.drawDialogs(); });
    pointer.key(ImGuiKey_Enter, true);
    pointer.frame([&] { desk.drawDialogs(); });
    pointer.key(ImGuiKey_Enter, false);
    for (int i = 0; i < 2; ++i) pointer.frame([&] { desk.drawDialogs(); });
    CHECK(std::filesystem::exists(root / Roots::Folder::scenes / "levels" / "Level 1 The Yard.json"));
}

TEST("New Project makes a folder of what a folder's name can hold of the one typed, and none of spaces alone") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    // Nothing makes this folder, so every name in it is free.
    const std::filesystem::path games = std::filesystem::temp_directory_path() / scratch().filename();
    desk.state.person.recentProjects = {(games / "harbor").string()};
    Pointer pointer;
    NewProjectDialog dialog;
    const auto frame = [&] { pointer.frame([&] { dialog.draw(desk.state); }); };
    const auto press = [&](ImGuiKey key) {
        pointer.key(key, true);
        frame();
        pointer.key(key, false);
        frame();
    };
    const auto create = [&](const char* name) {
        desk.state.shell.requests.post(NewProject{});
        // The dialog opens, its field asks for the keyboard, and the field gets it.
        for (int i = 0; i < 3; ++i) frame();
        ImGui::GetIO().AddInputCharactersUTF8(name);
        frame();
        press(ImGuiKey_Enter);
        return desk.state.shell.requests.consume<VkmRun>();
    };

    CHECK(!create("  "));
    press(ImGuiKey_Escape);
    const std::optional<VkmRun> made = create("Hidden/Garden? ");
    REQUIRE(made);
    REQUIRE(made->words.size() > 1);
    CHECK(std::filesystem::path(made->words[1]) == games / "HiddenGarden");
}

TEST("New Project keeps its dialog open over a folder that holds files, which vkm refuses, and makes one in an empty folder") {
    openProject();
    const std::filesystem::path games = scratch() / "games";
    writeText(games / "harbor" / "notes.txt", "");
    std::filesystem::create_directories(games / "dock");
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    NewProjectDialog dialog;
    const auto frame = [&] { pointer.frame([&] { dialog.draw(desk.state); }); };
    const auto type = [&](const char* field, const std::string& text) {
        ImGuiID id = 0;
        pointer.frame([&] {
            dialog.draw(desk.state);
            if (!ImGui::BeginPopupModal("New Project")) return;
            id = ImGui::GetID(field);
            ImGui::EndPopup();
        });
        REQUIRE(id != 0);
        // As a double click on the field does, this selects what it holds.
        ImGui::ActivateItemByID(id);
        ImGui::GetCurrentContext()->NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        frame();
        ImGui::GetIO().AddInputCharactersUTF8(text.c_str());
        frame();
    };
    const auto create = [&](const std::string& name) {
        type("##NewProjectName", name);
        for (const bool down : {true, false}) {
            pointer.key(ImGuiKey_Enter, down);
            frame();
        }
        return desk.state.shell.requests.consume<VkmRun>();
    };

    desk.state.shell.requests.post(NewProject{});
    frame();
    frame();
    type("##NewProjectParent", games.string());
    CHECK(!create("harbor"));
    CHECK(widthOf("New Project") > 0.0f);

    const std::optional<VkmRun> made = create("dock");
    REQUIRE(made);
    REQUIRE(made->words.size() > 1);
    CHECK(std::filesystem::path(made->words[1]) == games / "dock");
    CHECK(widthOf("New Project") == 0.0f);
}

TEST("Enter at the unsaved-changes prompt saves, wherever the keyboard last stood") {
    const std::filesystem::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Cube);
    desk.session.saveAs(desk.ec.frame, desk.state, level);
    const std::string saved = readText(level);
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Sphere);

    // As in the editor: the keyboard moves between items, and resolve() runs before each frame.
    Pointer pointer;
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const auto frame = [&] {
        desk.state.shell.changes.resolve(desk.ec, module);
        pointer.frame([&] { desk.drawDialogs(); });
    };
    const auto press = [&](ImGuiKey key) {
        pointer.key(key, true);
        frame();
        pointer.key(key, false);
        frame();
    };

    // Use the keyboard first, by leaving a dialog with Escape.
    desk.state.shell.requests.post(Request::SaveSceneAs);
    frame();
    frame();
    frame();
    press(ImGuiKey_Escape);

    desk.state.shell.changes.request(WorldChange::New);
    frame();
    frame();
    frame();
    press(ImGuiKey_Enter);
    frame();
    CHECK(desk.state.shell.changes.pending() == WorldChange::None);
    CHECK(!holds(level, saved));
}
