// Where the editor keeps its settings, and the two settings windows.

#include <algorithm>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "core/host_chrome.h"
#include "editor_settings.h"
#include "input/editor_keybinds.h"
#include "io/json/reflect_json.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "panels/preferences_panel.h"
#include "panels/project_settings_panel.h"
#include "session/project/project_controller.h"
#include "session/scene_recovery.h"
#include "ui/editor_keys.h"
#include "ui/style/editor_style.h"
#include "vkm_platform/input/input_state.h"
#include "window_names.h"

#include "editor/desk.h"
#include "harness/check.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

ImGuiID railRowId(const char* window, const char* page) {
    ImGui::Begin(window);
    ImGui::BeginChild("##pages");
    ImGui::PushID(page);
    const ImGuiID row = ImGui::GetID("##row");
    ImGui::PopID();
    ImGui::EndChild();
    ImGui::End();
    return row;
}

ImRect childRect(const char* window, const char* child) {
    ImGui::Begin(window);
    ImGui::BeginChild(child);
    const ImRect rect = ImGui::GetCurrentWindow()->Rect();
    ImGui::EndChild();
    ImGui::End();
    return rect;
}

ImGuiID hoveredId() {
    return ImGui::GetCurrentContext()->HoveredId;
}

// No control is smaller than the font, so steps of half of it land on each.
bool walkTo(Pointer& pointer, const std::function<void()>& draw, const ImRect& area, float font, const std::function<bool()>& found) {
    const float step = font * 0.5f;
    for (float y = area.Min.y; y < area.Max.y; y += step) {
        for (float x = area.Min.x; x < area.Max.x; x += step) {
            pointer.moveTo({x, y});
            pointer.frame(draw);
            if (found()) return true;
        }
    }
    return false;
}

} // namespace

TEST("the project's editor settings come back as they went, and only for scenes still on disk") {
    const std::filesystem::path root = openProject();
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    const std::string gone  = (root / Roots::Folder::scenes / "gone.json").string();
    writeText(level, "{}");

    EditorState saved;
    saved.project.gizmos.colliders  = true;
    saved.project.gizmos.lights     = false;
    saved.project.display.mode      = RenderMode::Wireframe;
    saved.project.display.gridAxisX = false;
    saved.project.display.gridAxisY = true;
    saved.project.display.gridAxisZ = true;

    EditorViewpoint view;
    view.position = {1.0f, 2.0f, 3.0f};
    view.yaw      = 0.5f;

    saved.project.sceneViews["scenes/level.json"] = view;
    saved.project.sceneViews["scenes/gone.json"]  = view;
    saved.project.recentScenes                    = {level, gone};
    REQUIRE(EditorSettings::save(saved));

    ProjectView read;
    REQUIRE(EditorSettings::load(read));
    CHECK(ReflectJson::toJson(read.gizmos) == ReflectJson::toJson(saved.project.gizmos));
    CHECK(read.display.mode == RenderMode::Wireframe);
    CHECK(!read.display.gridAxisX);
    CHECK(read.display.gridAxisY);
    CHECK(read.display.gridAxisZ);
    CHECK(read.recentScenes == std::vector<std::string>{level});
    REQUIRE(read.sceneViews.count("scenes/level.json") == 1);
    CHECK(read.sceneViews.count("scenes/gone.json") == 0);
    CHECK(read.sceneViews["scenes/level.json"].position == view.position);
    CHECK(read.sceneViews["scenes/level.json"].yaw == view.yaw);
}

TEST("the editor keeps what a project shows in the person's folder, a file for each project, and none in the project's") {
    const std::filesystem::path first = openProject("first");
    EditorState shown;
    shown.project.gizmos.colliders = true;
    REQUIRE(EditorSettings::save(shown));

    const std::filesystem::path kept = EditorSettings::pathFor(first);
    CHECK(std::filesystem::exists(kept));
    CHECK(kept.parent_path() == EditorSettings::folder() / "projects");
    CHECK(!std::filesystem::exists(first / "editor_settings.json"));
    CHECK(EditorSettings::pathFor(first / "") == kept);
    CHECK(EditorSettings::pathFor(first / Roots::Folder::scenes / "..") == kept);

    const std::filesystem::path second = openProject("second");
    CHECK(EditorSettings::pathFor(second) != kept);
    ProjectView other;
    CHECK(!EditorSettings::load(other));
    CHECK(!other.gizmos.colliders);

    Roots::setProjectRoot(first);
    ProjectView again;
    REQUIRE(EditorSettings::load(again));
    CHECK(again.gizmos.colliders);
}

TEST("a project's file and a scene's crash copy are named one way, the names the editor always gave them") {
    // Names that an earlier build wrote, so a person's existing files are still found.
#if defined(_WIN32)
    const std::filesystem::path project = "C:/vkm/harbor";
    const char* projectFile = "6883f40c83d5d494.json";
    const char* sceneFile   = "17fcc62679bae9c8.json";
#else
    const std::filesystem::path project = "/vkm/harbor";
    const char* projectFile = "4e4fc19d79f70947.json";
    const char* sceneFile   = "add5aefef8d11ccd.json";
#endif
    const std::filesystem::path scene    = project / Roots::Folder::scenes / "main.json";
    const std::filesystem::path copies   = "copies";
    const std::filesystem::path untitled = SceneRecovery::pathFor(copies, project, "");

    CHECK(EditorSettings::fileFor(project) == projectFile);
    CHECK(EditorSettings::fileFor(project / "") == projectFile);
    CHECK(EditorSettings::pathFor(project).filename() == projectFile);
    CHECK(SceneRecovery::pathFor(copies, project, scene.string()) == copies / sceneFile);
    CHECK(untitled.filename() == EditorSettings::fileFor(project / "(untitled)"));
}

TEST("an older project's editor_settings.json is left where it is, read by nothing: the project opens on the defaults once") {
    const std::filesystem::path root = openProject();
    writeText(root / "editor_settings.json", R"({ "version": 7, "gizmos": { "colliders": true } })");
    ProjectView read;
    CHECK(!EditorSettings::load(read));
    CHECK(!read.gizmos.colliders);
    CHECK(std::filesystem::exists(root / "editor_settings.json"));
}

TEST("a person's preferences, panels and tool follow them across projects, and a file of another version is read as the defaults") {
    openProject("first");
    Person saved;
    saved.prefs.camera.moveSpeed  = 25.0f;
    saved.prefs.snapEnabled       = true;
    saved.prefs.keybinds.playStop = KeyBind{Key::F7, KEY_MOD_SHIFT};
    saved.panels.showTerrain      = true;
    saved.panels.showHierarchy    = false;
    saved.tool                    = EditorTool::Rotate;
    saved.gizmoMode               = GizmoMode::World;
    saved.recentProjects          = {"/somewhere/else"};
    saved.recentCreated           = {"Point Light", "Cube"};
    REQUIRE(EditorSettings::saveUser(saved));

    openProject("second");
    Person read;
    EditorSettings::loadUser(read);
    CHECK(read.prefs.camera.moveSpeed == 25.0f);
    CHECK(read.prefs.snapEnabled);
    CHECK(read.prefs.keybinds.playStop == KeyBind{Key::F7, KEY_MOD_SHIFT});
    CHECK(read.panels.showTerrain);
    CHECK(!read.panels.showHierarchy);
    CHECK(read.tool == EditorTool::Rotate);
    CHECK(read.gizmoMode == GizmoMode::World);
    CHECK(read.recentProjects == std::vector<std::string>{"/somewhere/else"});
    CHECK(read.recentCreated == std::vector<std::string>{"Point Light", "Cube"});

    // A file of another version could mean something else, so none of it is used.
    const std::filesystem::path project = EditorSettings::pathFor(openProject("third"));
    writeText(project, "{ \"version\": 1, \"gizmos\": { \"colliders\": true } }");
    ProjectView fresh;
    CHECK(!EditorSettings::load(fresh));
    CHECK(!fresh.gizmos.colliders);
    // The lit picture, with the ground's grid, which a game never draws.
    CHECK(fresh.display.mode == RenderMode::Lit);
    CHECK(fresh.display.gridAxisX);
    CHECK(!fresh.display.gridAxisY);
    CHECK(fresh.display.gridAxisZ);
    CHECK(countInLog("Editor settings is version 1") == 1);
}

TEST("a person's file of another version is refused whole: its keys are the defaults, said once, and written back in the engine's words") {
    openProject();
    // Version 3 named its keys as ImGui does.
    const std::string keys = R"({ "version": 3, "preferences": { "keybinds": {
        "terrainBrushSmaller": { "key": "Comma", "mods": 0 },
        "playStop": { "key": "F7", "mods": 2 }
    } } })";
    const std::filesystem::path file = EditorSettings::folder() / "editor_user.json";
    writeText(file, keys);
    Person read;
    EditorSettings::loadUser(read);
    const Person defaults;
    CHECK(read.prefs.keybinds.terrainBrushSmaller == defaults.prefs.keybinds.terrainBrushSmaller);
    CHECK(read.prefs.keybinds.playStop == defaults.prefs.keybinds.playStop);
    CHECK(countInLog("Per-user editor settings is version 3") == 1);

    // A key whose name in the engine differs from ImGui's.
    read.prefs.keybinds.ejectView = KeyBind{Key::PageDown, KEY_MOD_CTRL};
    REQUIRE(EditorSettings::saveUser(read));
    const nlohmann::json written = nlohmann::json::parse(readText(file));
    CHECK(written["version"] == 4);
    CHECK(written["preferences"]["keybinds"]["ejectView"]["key"] == "Page Down");
    Person again;
    EditorSettings::loadUser(again);
    CHECK(again.prefs.keybinds.ejectView == KeyBind{Key::PageDown, KEY_MOD_CTRL});
}

TEST("Project Settings binds an action to the next key or button pressed, the session takes it, and File > Save writes it by name") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    desk.ec.frame.project.actions                = {{"Jump", {InputBinding::key(Key::Space)}}};
    desk.state.project.saved                     = desk.ec.frame.project;
    desk.state.person.panels.showProjectSettings = true;

    Pointer pointer;
    ProjectSettingsPanel panel;
    InputState& hand = bench.frame.device;

    const auto draw = [&] { panel.draw(desk.ec); };

    // The id that the window gives the action's "+", on the Input page.
    ImGuiID input = 0;
    pointer.frame([&] {
        draw();
        input = railRowId(PROJECT_SETTINGS_WINDOW, "Input");
    });
    ImGui::ActivateItemByID(input);
    pointer.frame(draw);
    ImGuiID plus = 0;
    pointer.frame([&] {
        draw();
        ImGui::Begin(PROJECT_SETTINGS_WINDOW);
        ImGui::BeginChild("Input");
        ImGui::PushID(0);
        plus = ImGui::GetID("###bind");
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::End();
    });

    ImGui::ActivateItemByID(plus);
    pointer.frame(draw);
    hand.setKey(Key::KeypadAdd, true);
    pointer.frame(draw);
    hand.setKey(Key::KeypadAdd, false);
    ImGui::ActivateItemByID(plus);
    pointer.frame(draw);
    hand.setButton(MouseButton::Button4, true);
    pointer.frame(draw);
    hand.setButton(MouseButton::Button4, false);

    const std::vector<InputBinding>& bound = desk.ec.frame.project.actions[0].bindings;
    REQUIRE(bound.size() == 3);
    CHECK(bound[1].is(Key::KeypadAdd));
    CHECK(bound[2].is(MouseButton::Button4));

    // No file holds the new bindings yet.
    pointer.frame(draw);
    CHECK(desk.ec.frame.input.bindings("Jump").size() == 3);
    CHECK(unsaved(desk.state, desk.ec.frame.project));
    CHECK(!std::filesystem::exists(root / Project::FILE));

    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!desk.state.project.unsaved(desk.ec.frame.project));
    const nlohmann::json file = nlohmann::json::parse(readText(root / Project::FILE));
    CHECK(file["actions"]["Jump"] == nlohmann::json::parse(R"(["Space", "Keypad +", "Mouse 4"])"));
    const std::optional<Project> written = loadProject(root);
    REQUIRE(written);
    Project read = *written;
    REQUIRE(read.actions.size() == 1);
    REQUIRE(read.actions[0].bindings.size() == 3);
    CHECK(read.actions[0].bindings[1].is(Key::KeypadAdd));
    CHECK(read.actions[0].bindings[2].is(MouseButton::Button4));
}

TEST("while Project Settings waits for a key, a left press on a control clicks it and binds nothing, one on no control binds the left button, and leaving the page ends the wait") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.ec.frame.project.actions = {{"Jump", {InputBinding::key(Key::Space)}}};
    desk.state.project.saved      = desk.ec.frame.project;
    bool& shown                   = desk.state.person.panels.showProjectSettings;
    shown                         = true;

    Pointer pointer;
    ProjectSettingsPanel panel;
    InputState& hand = bench.frame.device;
    const std::vector<InputBinding>& bound = desk.ec.frame.project.actions[0].bindings;

    // As the editor draws it, only while it is shown.
    const auto draw = [&] {
        if (shown) panel.draw(desk.ec);
    };
    const auto page = [&](const char* name) {
        ImGuiID row = 0;
        pointer.frame([&] {
            draw();
            row = railRowId(PROJECT_SETTINGS_WINDOW, name);
        });
        ImGui::ActivateItemByID(row);
        pointer.frame(draw);
    };
    // ImGui and the device both see the left button go down, then up.
    const auto click = [&] {
        for (const bool down : {true, false}) {
            pointer.button(down);
            hand.setButton(MouseButton::Left, down);
            pointer.frame(draw);
        }
    };
    const auto strike = [&](Key key) {
        for (const bool down : {true, false}) {
            hand.setKey(key, down);
            pointer.frame(draw);
        }
    };
    const auto words = [&] {
        std::string text;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            draw();
            text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return text;
    };

    page("Input");
    ImGuiID plus  = 0;
    ImGuiID close = 0;
    ImGuiID fonts = 0;
    ImRect  room;
    ImRect  rail;
    ImRect  bar;
    float   below = 0.0f;
    float   font  = 0.0f;
    pointer.frame([&] {
        draw();
        fonts = railRowId(PROJECT_SETTINGS_WINDOW, "Fonts");
        rail  = childRect(PROJECT_SETTINGS_WINDOW, "##pages");
        ImGui::Begin(PROJECT_SETTINGS_WINDOW);
        close = ImGui::GetID("#CLOSE");
        bar   = ImGui::GetCurrentWindow()->TitleBarRect();
        font  = ImGui::GetFontSize();
        ImGui::BeginChild("Input");
        ImGui::PushID(0);
        plus = ImGui::GetID("###bind");
        ImGui::PopID();
        room = ImGui::GetCurrentWindow()->Rect();
        below = ImGui::GetCursorScreenPos().y;
        ImGui::EndChild();
        ImGui::End();
    });
    // Under the page's last row.
    REQUIRE(below < room.Max.y);
    const ImVec2 blank(room.GetCenter().x, (below + room.Max.y) * 0.5f);
    const auto listen = [&] {
        ImGui::ActivateItemByID(plus);
        pointer.frame(draw);
        REQUIRE(panel.isListening());
    };

    REQUIRE(walkTo(pointer, draw, room, font, [&] { return hoveredId() == plus; }));
    click();
    REQUIRE(panel.isListening());
    click();
    CHECK(!panel.isListening());
    CHECK(bound.size() == 1u);

    // A key binds though the pointer stays on the "+".
    click();
    strike(Key::KeypadAdd);
    REQUIRE(bound.size() == 2u);
    CHECK(bound[1].is(Key::KeypadAdd));
    CHECK(!panel.isListening());

    listen();
    page("Fonts");
    CHECK(!panel.isListening());
    page("Input");
    strike(Key::KeypadSubtract);
    CHECK(bound.size() == 2u);

    listen();
    REQUIRE(walkTo(pointer, draw, rail, font, [&] { return hoveredId() == fonts; }));
    click();
    CHECK(!panel.isListening());
    CHECK(bound.size() == 2u);
    CHECK(words().find("Fonts") != std::string::npos);

    page("Input");
    listen();
    REQUIRE(walkTo(pointer, draw, bar, font, [&] { return hoveredId() == close; }));
    click();
    CHECK(!shown);
    CHECK(!panel.isListening());
    CHECK(bound.size() == 2u);

    shown = true;
    listen();
    pointer.moveTo({blank.x, blank.y});
    pointer.frame(draw);
    REQUIRE(hoveredId() == 0);
    click();
    CHECK(!panel.isListening());
    REQUIRE(bound.size() == 3u);
    CHECK(bound[2].is(MouseButton::Left));
}

TEST("while Preferences waits for a key, a click on the row's own button ends the wait, as on the lit \"+\" of Project Settings") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.person.panels.showPreferences = true;
    Pointer pointer;
    PreferencesPanel panel;
    const auto draw  = [&] { panel.draw(desk.ec); };
    const auto click = [&] {
        for (const bool down : {true, false}) {
            pointer.button(down);
            pointer.frame(draw);
        }
    };

    ImGuiID keys = 0;
    pointer.frame([&] {
        draw();
        keys = railRowId(PREFERENCES_WINDOW, "Keys & Mouse");
    });
    ImGui::ActivateItemByID(keys);
    pointer.frame(draw);

    // The rows are below the fixed controls, so the page is scrolled to its end.
    std::vector<ImGuiID> buttons;
    ImRect room;
    float  font = 0.0f;
    pointer.frame([&] {
        draw();
        ImGui::Begin(PREFERENCES_WINDOW);
        font = ImGui::GetFontSize();
        ImGui::BeginChild("Keys & Mouse");
        ImGui::SetScrollY(ImGui::GetScrollMaxY());
        for (const KeybindEntry& entry : KEYBINDS) {
            const KeyLabel key = keyLabel(desk.state.person.prefs.keybinds.*entry.field);
            buttons.push_back(ImGui::GetID((std::string(key.buf) + "##" + entry.label).c_str()));
        }
        room = ImGui::GetCurrentWindow()->Rect();
        ImGui::EndChild();
        ImGui::End();
    });
    REQUIRE(walkTo(pointer, draw, room, font, [&] {
        return std::find(buttons.begin(), buttons.end(), hoveredId()) != buttons.end();
    }));
    click();
    REQUIRE(panel.isCapturingKey());
    click();
    CHECK(!panel.isCapturingKey());
    click();
    CHECK(panel.isCapturingKey());
}

TEST("an edit to the project's settings is the session's as it ends, as an open's is, and the file's only once saved") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    desk.ec.frame.project.tickRate = 50;
    desk.ec.frame.project.actions  = {{"Jump", {InputBinding::key(Key::Space)}}};
    ProjectController::apply(desk.ec, false);
    CHECK_NEAR(desk.ec.frame.clock.fixedStep(), 1.0f / 50.0f, 1e-6f);
    CHECK(desk.ec.frame.input.bindings("Jump").size() == 1u);
    CHECK(desk.state.project.unsaved(desk.ec.frame.project));
    CHECK(!std::filesystem::exists(root / Project::FILE));

    REQUIRE(ProjectController::save(desk.ec.frame.project, desk.state));
    CHECK(!desk.state.project.unsaved(desk.ec.frame.project));
    CHECK(desk.state.project.saved.tickRate == 50u);
    const std::optional<Project> written = loadProject(root);
    REQUIRE(written);
    Project read = *written;
    CHECK(read.tickRate == 50u);
}

TEST("Project Settings has no Save and no unsaved words of its own: an edit there is the work's to save, as the top bar marks it") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    desk.state.project.saved                     = desk.ec.frame.project;
    desk.state.person.panels.showProjectSettings = true;
    Pointer pointer;
    ProjectSettingsPanel panel;

    const auto shown = [&] {
        std::string words;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            panel.draw(desk.ec);
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return words;
    };
    const std::string before = shown();
    CHECK(before.find(ProjectController::SAVED_BY) != std::string::npos);
    CHECK(!unsaved(desk.state, desk.ec.frame.project));

    desk.ec.frame.project.icon = "assets/icon.png";
    const std::string after = shown();
    CHECK(after.find("Unsaved") == std::string::npos);
    CHECK(after.find(ProjectController::SAVED_BY) != std::string::npos);
    CHECK(unsaved(desk.state, desk.ec.frame.project));

    // The window has no Save of its own, so activating the id one would have writes nothing.
    ImGuiID save = 0;
    pointer.frame([&] {
        panel.draw(desk.ec);
        ImGui::Begin(PROJECT_SETTINGS_WINDOW);
        save = ImGui::GetID("Save");
        ImGui::End();
    });
    ImGui::ActivateItemByID(save);
    pointer.frame([&] { panel.draw(desk.ec); });
    pointer.frame([&] { panel.draw(desk.ec); });
    CHECK(!std::filesystem::exists(root / Project::FILE));
    CHECK(unsaved(desk.state, desk.ec.frame.project));
}

TEST("a settings window keeps its one size, whatever an older layout saved, and its rail picks the page it shows") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.person.panels.showPreferences = true;
    Pointer pointer;
    // The layout of an older editor, which kept Preferences smaller.
    ImGui::LoadIniSettingsFromMemory("[Window][Preferences]\nPos=60,60\nSize=620,480\nCollapsed=0\n");
    PreferencesPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    const auto shown = [&] {
        std::string words;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            draw();
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return words;
    };
    const std::string camera  = shown();
    const ImGuiWindow* window = ImGui::FindWindowByName(PREFERENCES_WINDOW);
    REQUIRE(window);
    CHECK(window->Size.x == EditorStyle::px(EditorStyle::SETTINGS_WIDTH));
    CHECK(window->Size.y == EditorStyle::px(EditorStyle::SETTINGS_HEIGHT));
    CHECK(camera.find("Move Speed") != std::string::npos);
    CHECK(camera.find("Snap Translate") == std::string::npos);

    ImGuiID gizmo = 0;
    pointer.frame([&] {
        draw();
        gizmo = railRowId(PREFERENCES_WINDOW, "Gizmo");
    });
    ImGui::ActivateItemByID(gizmo);
    pointer.frame(draw);
    const std::string snaps = shown();
    CHECK(snaps.find("Snap Translate") != std::string::npos);
    CHECK(snaps.find("Move Speed") == std::string::npos);
}

TEST("a settings window opens with the keyboard on the page it shows, not on its footer's button") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.person.panels.showPreferences = true;
    Pointer pointer;
    PreferencesPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    for (int frame = 0; frame < 3; ++frame) pointer.frame(draw);

    // The window's own first item is the footer's Reset to Defaults, and Enter would press it.
    ImGuiID camera = 0;
    pointer.frame([&] {
        draw();
        camera = railRowId(PREFERENCES_WINDOW, "Camera");
    });
    CHECK(ImGui::GetCurrentContext()->NavId == camera);
}

TEST("the frame cap row keeps to its range, a step past the top too") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.person.prefs.fpsCap           = 990;
    desk.state.person.panels.showPreferences = true;
    Pointer pointer;
    PreferencesPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID display = 0;
    pointer.frame([&] {
        draw();
        display = railRowId(PREFERENCES_WINDOW, "Display");
    });
    ImGui::ActivateItemByID(display);
    pointer.frame(draw);
    ImGuiID plus = 0;
    pointer.frame([&] {
        draw();
        ImGui::Begin(PREFERENCES_WINDOW);
        ImGui::BeginChild("Display");
        ImGui::PushID("fpsCap");
        ImGui::PushID("##v");
        plus = ImGui::GetID("+");
        ImGui::PopID();
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::End();
    });
    ImGui::ActivateItemByID(plus);
    pointer.frame(draw);
    CHECK(desk.state.person.prefs.fpsCap == 1000);
}

TEST("the editor's grid stays off the game's picture while the game holds the view, and comes back ejected and stopped") {
    EditorState state;
    state.project.display.mode      = RenderMode::Wireframe;
    state.project.display.gridAxisX = true;
    state.project.display.gridAxisZ = true;

    InputOwnership editing;
    InputOwnership playing;
    playing.playing = true;
    InputOwnership ejected = playing;
    ejected.ejected = true;

    const HostChrome::Display inPlay = displayedView(state.project.display, playing.gameHasViewport());
    CHECK(!inPlay.gridShown());
    CHECK(inPlay.mode == RenderMode::Wireframe);
    CHECK(displayedView(state.project.display, ejected.gameHasViewport()).gridShown());
    CHECK(displayedView(state.project.display, editing.gameHasViewport()).gridShown());
    // The editor's choice of grid is unchanged meanwhile, for its file and for Stop.
    CHECK(state.project.display.gridAxisX);
    CHECK(state.project.display.gridAxisZ);
}

// A folder name on Windows is UTF-16, so only a system whose names are bytes can have this one.
#if !defined(_WIN32)

TEST("a project in a folder whose name is not UTF-8 opens and is left out of the recent ones, so the person's settings save") {
    const std::filesystem::path root = openProject("caf\xe9");
    writeText(root / Project::FILE, R"({"name": "quay"})");
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    CHECK(desk.state.person.recentProjects.empty());
    CHECK(countInLog("is not kept among the recent projects") == 1);
    CHECK(EditorSettings::saveUser(desk.state.person));
}

#endif
