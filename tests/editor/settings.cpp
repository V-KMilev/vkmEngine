// Where the editor keeps its settings, and the two settings windows.

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "base/reflect/reflect.h"
#include "cook/import_settings.h"
#include "core/clock.h"
#include "core/graphics.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "core/project_boot.h"
#include "editor_settings.h"
#include "input/editor_keybinds.h"
#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "overlays/gizmo/shown_kinds.h"
#include "panels/preferences_panel.h"
#include "panels/project_settings_panel.h"
#include "panels/render_settings_panel.h"
#include "session/project/project_controller.h"
#include "session/scene_recovery.h"
#include "system/render/render_system.h"
#include "system/ui/ui_fonts.h"
#include "ui/editor_keys.h"
#include "ui/rows.h"
#include "ui/style/editor_style.h"
#include "undo/settings_edit_command.h"
#include "vkm_platform/input/input_state.h"
#include "window_names.h"

#include "editor/desk.h"
#include "harness/art.h"
#include "harness/backend.h"
#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/projects.h"
#include "harness/scratch.h"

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

// How many pixels of the pointer's line are on the item it stands on, where it is left.
float widthUnder(Pointer& pointer, const std::function<void()>& draw) {
    const ImGuiID item = hoveredId();
    const ImVec2 at = ImGui::GetIO().MousePos;
    float width = -1.0f;
    for (const float step : {-1.0f, 1.0f}) {
        for (float x = at.x; hoveredId() == item; width += 1.0f) {
            x += step;
            pointer.moveTo({x, at.y});
            pointer.frame(draw);
        }
        pointer.moveTo({at.x, at.y});
        pointer.frame(draw);
    }
    return width;
}

// Project Settings open on one page, where each press is a gesture of its own, as the editor ends one in a frame that holds nothing.
struct SettingsPage {
    SettingsPage(Desk& on, const char* page) : desk(on), name(page) {
        desk.state.project.saved                     = desk.ec.frame.project;
        desk.state.person.panels.showProjectSettings = true;
        ImGuiID row = 0;
        pointer.frame([&] {
            panel.draw(desk.ec);
            row = railRowId(PROJECT_SETTINGS_WINDOW, name);
        });
        press(row);
    }

    void draw() {
        pointer.frame([&] { panel.draw(desk.ec); });
    }

    // Run @p look among the page's widgets, inside the list entries @p entries.
    void among(const std::vector<int>& entries, const std::function<void()>& look) {
        pointer.frame([&] {
            panel.draw(desk.ec);
            ImGui::Begin(PROJECT_SETTINGS_WINDOW);
            ImGui::BeginChild(name);
            for (const int entry : entries) ImGui::PushID(entry);
            look();
            for (size_t i = 0; i < entries.size(); ++i) ImGui::PopID();
            ImGui::EndChild();
            ImGui::End();
        });
    }

    ImGuiID idOf(const char* label, const std::vector<int>& entries = {}) {
        ImGuiID id = 0;
        among(entries, [&] { id = ImGui::GetID(label); });
        return id;
    }

    void press(ImGuiID item) {
        ImGui::ActivateItemByID(item);
        draw();
        desk.state.document.commands.endGesture();
    }

    void enter(const std::string& typed) {
        ImGui::GetIO().AddInputCharactersUTF8(typed.c_str());
        draw();
        for (const bool down : {true, false}) {
            pointer.key(ImGuiKey_Enter, down);
            draw();
        }
        desk.state.document.commands.endGesture();
    }

    std::string words() {
        std::string text;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            panel.draw(desk.ec);
            text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return text;
    }

    // words(), a tooltip's too: a few long frames without movement last longer than its delay.
    std::string restedWords() {
        ImGui::GetIO().DeltaTime = 0.25f;
        for (int rest = 0; rest < 3; ++rest) draw();
        return words();
    }

    // All that is said while the pointer goes down the page's labels and rests on each.
    std::string wordsOverLabels() {
        ImRect room;
        float font = 0.0f;
        among({}, [&] {
            room = ImGui::GetCurrentWindow()->WorkRect;
            font = ImGui::GetFontSize();
        });
        std::string said;
        for (float y = room.Min.y; y < room.Max.y; y += 0.5f * font) {
            pointer.moveTo({room.Min.x + font, y});
            said += restedWords();
        }
        return said;
    }

    Desk&                desk;
    const char*          name;
    Pointer              pointer;
    ProjectSettingsPanel panel;
};

} // namespace

TEST("the project's editor settings come back as they went, and only for scenes still on disk") {
    const std::filesystem::path root = openProject();
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    const std::string gone  = (root / Roots::Folder::scenes / "gone.json").string();
    writeText(level, "{}");

    EditorState saved;
    saved.project.gizmos.hidden     = {DebugCategory::Lights, DebugCategory::Bounds};
    saved.project.gizmos.overGame   = {DebugCategory::Colliders};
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
    CHECK(Reflect::same(read.gizmos, saved.project.gizmos));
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
    shown.project.gizmos.hidden = {DebugCategory::Colliders};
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
    CHECK(other.gizmos.hidden.empty());

    Roots::setProjectRoot(first);
    ProjectView again;
    REQUIRE(EditorSettings::load(again));
    CHECK(isIn(again.gizmos.hidden, DebugCategory::Colliders));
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
    writeText(root / "editor_settings.json", R"({ "version": 7, "gizmos": { "hidden": ["Colliders"] } })");
    ProjectView read;
    CHECK(!EditorSettings::load(read));
    CHECK(read.gizmos.hidden.empty());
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
    writeText(project, R"({ "version": 1, "gizmos": { "hidden": ["Colliders"] } })");
    ProjectView fresh;
    CHECK(!EditorSettings::load(fresh));
    CHECK(fresh.gizmos.hidden.empty());
    // The lit picture, with the ground's grid, which a game never draws.
    CHECK(fresh.display.mode == RenderMode::Lit);
    CHECK(fresh.display.gridAxisX);
    CHECK(!fresh.display.gridAxisY);
    CHECK(fresh.display.gridAxisZ);
    CHECK(countInLog("Editor settings is version 1") == 1);
}

TEST("a project that opens is written among the person's recent ones at once, so a crash does not take it off the start screen") {
    const std::filesystem::path root = openProject();
    writeText(root / Project::FILE, R"({"name": "Harbor"})");
    Bench bench;
    ScriptModule module;
    REQUIRE(ProjectController::open(bench.desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    Person read;
    EditorSettings::loadUser(read);
    REQUIRE(read.recentProjects.size() == 1u);
    CHECK(std::filesystem::equivalent(read.recentProjects[0], root));
}

TEST("Play writes the editor's settings before the game runs, so a crash of the game takes none: a key, what the project shows, and where its scene is seen from") {
    const std::filesystem::path root = openProject();
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    writeText(level, R"({"version": 1, "entities": []})");
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    desk.open(level);
    REQUIRE(desk.state.document.path == level);

    EditorViewpoint looked;
    looked.position = {1.0f, 2.0f, 3.0f};
    bench.view.setViewpoint(looked);
    desk.state.project.gizmos.hidden          = {DebugCategory::Colliders};
    desk.state.person.prefs.keybinds.playStop = KeyBind{Key::F7, KEY_MOD_SHIFT};
    desk.startPlay();

    Person person;
    EditorSettings::loadUser(person);
    CHECK(person.prefs.keybinds.playStop == KeyBind{Key::F7, KEY_MOD_SHIFT});
    ProjectView project;
    REQUIRE(EditorSettings::load(project));
    CHECK(isIn(project.gizmos.hidden, DebugCategory::Colliders));
    CHECK(project.recentScenes == std::vector<std::string>{level});
    CHECK(project.sceneViews["scenes/level.json"].position == looked.position);
    desk.stop();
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
    const nlohmann::json written = parseJson(readText(file));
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
    const nlohmann::json file = parseJson(readText(root / Project::FILE));
    CHECK(file["actions"]["Jump"] == parseJson(R"(["Space", "Keypad +", "Mouse 4"])"));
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
    bool& shown = desk.state.person.panels.showProjectSettings;
    shown                         = true;

    Pointer pointer;
    ProjectSettingsPanel panel;
    InputState& hand = bench.frame.device;
    // Asked for anew each time, because an edit can move the list.
    const auto bound = [&]() -> const std::vector<InputBinding>& { return desk.ec.frame.project.actions[0].bindings; };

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
        room  = ImGui::GetCurrentWindow()->Rect();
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
    CHECK(bound().size() == 1u);

    // A key binds though the pointer stays on the "+".
    click();
    strike(Key::KeypadAdd);
    REQUIRE(bound().size() == 2u);
    CHECK(bound()[1].is(Key::KeypadAdd));
    CHECK(!panel.isListening());

    listen();
    page("Fonts");
    CHECK(!panel.isListening());
    page("Input");
    strike(Key::KeypadSubtract);
    CHECK(bound().size() == 2u);

    listen();
    REQUIRE(walkTo(pointer, draw, rail, font, [&] { return hoveredId() == fonts; }));
    click();
    CHECK(!panel.isListening());
    CHECK(bound().size() == 2u);
    CHECK(words().find("Fonts") != std::string::npos);

    page("Input");
    listen();
    REQUIRE(walkTo(pointer, draw, bar, font, [&] { return hoveredId() == close; }));
    click();
    CHECK(!shown);
    CHECK(!panel.isListening());
    CHECK(bound().size() == 2u);

    shown = true;
    listen();
    pointer.moveTo({blank.x, blank.y});
    pointer.frame(draw);
    REQUIRE(hoveredId() == 0);
    click();
    CHECK(!panel.isListening());
    REQUIRE(bound().size() == 3u);
    CHECK(bound()[2].is(MouseButton::Left));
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
    float font = 0.0f;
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

TEST("an edit to the project's settings is the session's at once, as an open's is, and the file's only once saved") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Project edited = desk.ec.frame.project;
    edited.tickRate = 50;
    edited.actions  = {{"Jump", {InputBinding::key(Key::Space)}}};
    editSettings(desk.ec.frame, desk.state, desk.ec.frame.project, edited, "Edit Project Settings");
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

TEST("the project's edits in one gesture are one step, and undo gives the session back only what its edit changed, fonts included") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::string title = "assets/fonts/title.ttf";
    addProjectFont(openCookingProject(), title);
    Project& project = desk.ec.frame.project;
    CommandStack& history = desk.state.document.commands;
    const auto edit = [&](const auto& change) {
        const Project before = project;
        change();
        editSettings(desk.ec.frame, desk.state, before, project, "Edit Project Settings");
    };
    edit([&] { project.tickRate = 40; });
    edit([&] { project.tickRate = 50; });
    history.endGesture();
    edit([&] { project.fonts = {title}; });
    history.endGesture();
    REQUIRE(history.undoDepth() == 2u);
    CHECK(uiFont(desk.resources(), title));

    // Outside the history, as Save As names it.
    project.entryScene = "scenes/level.json";
    history.undo(desk.scene(), desk.state);
    CHECK(!uiFont(desk.resources(), title));
    CHECK_NEAR(desk.ec.frame.clock.fixedStep(), 1.0f / 50.0f, 1e-6f);
    history.undo(desk.scene(), desk.state);
    CHECK_NEAR(desk.ec.frame.clock.fixedStep(), 1.0f / static_cast<float>(Project{}.tickRate), 1e-6f);
    CHECK(project.entryScene == "scenes/level.json");
}

TEST("Render Settings' Reset is one step, which undo takes back at once: the project's look, or in play the game's own, which an edit of another setting leaves alone") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    bench.render->setBackend(std::make_unique<BlankBackend>(), bench.frame.window.get());
    Project& project = desk.ec.frame.project;
    const Graphics& graphics = desk.ec.frame.graphics;
    CommandStack& history = desk.state.document.commands;
    project.render.exposure = 3.0f;
    openProject(desk.ec.frame, project);

    Pointer pointer;
    RenderSettingsPanel panel;
    const auto draw = [&] { panel.draw(desk.ec, desk.play.isPlaying()); };
    const float unset = RenderSettings{}.exposure;
    for (const bool playing : {false, true}) {
        if (playing) desk.startPlay();
        ImGuiID reset = 0;
        pointer.frame([&] {
            draw();
            reset = ImGui::GetID("Reset to Defaults");
        });
        ImGui::ActivateItemByID(reset);
        pointer.frame(draw);
        CHECK(graphics.settings().exposure == unset);
        CHECK(project.render.exposure == (playing ? 3.0f : unset));
        REQUIRE(history.undoDepth() == 1u);
        history.undo(desk.scene(), desk.state);
        CHECK(graphics.settings().exposure == 3.0f);
        CHECK(project.render.exposure == 3.0f);
    }

    RenderSettings dream = graphics.settings();
    dream.exposure = 5.0f;
    desk.ec.frame.graphics.set(dream);
    Project edited = project;
    edited.version = "2.0";
    editSettings(desk.ec.frame, desk.state, project, edited, "Edit Project Settings");
    CHECK(graphics.settings().exposure == 5.0f);
    // The edit outlives the session, so Stop does not say that it was discarded.
    desk.stop();
    CHECK(project.version == "2.0");
    CHECK(!desk.said("discarded"));
}

TEST("an image that is no strip is refused as the grading table, which leaves the look and the way the image is read as they were") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    bench.render->setBackend(std::make_unique<BlankBackend>(), bench.frame.window.get());
    const std::string wall = "assets/textures/wall.png";
    const std::string dusk = "assets/grading/dusk.png";
    writeImage(root / wall, 4, 4, 3, std::vector<uint8_t>(4 * 4 * 3));
    writeImage(root / dusk, 4, 2, 3, std::vector<uint8_t>(4 * 2 * 3));
    const std::string& table = desk.ec.frame.project.render.gradingLut;

    Pointer pointer;
    RenderSettingsPanel panel;
    const auto draw = [&] { panel.draw(desk.ec, false); };
    const auto pick = [&](const char* searched) {
        ImGuiID button = 0;
        pointer.frame([&] {
            draw();
            ImGui::PushID("Output");
            ImGui::PushID("gradingLut");
            button = ImGui::GetID("Pick...");
            ImGui::PopID();
            ImGui::PopID();
        });
        ImGui::ActivateItemByID(button);
        pointer.frame(draw);
        pointer.frame(draw);
        ImGui::GetIO().AddInputCharactersUTF8(searched);
        pointer.frame(draw);
        for (const bool down : {true, false}) {
            pointer.key(ImGuiKey_Enter, down);
            pointer.frame(draw);
        }
    };

    pick("wall");
    CHECK(desk.said("not a strip"));
    CHECK(table.empty());
    CHECK(ImportSettings::of(root / wall).mips);
    pick("dusk");
    CHECK(table == dusk);
    CHECK(!ImportSettings::of(root / dusk).mips);
}

TEST("a click on a key of Project Settings opens its menu, which makes it push below zero, as the session and project.json then have it, or removes it") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    desk.ec.frame.project.actions = {{"Move/Forward", {InputBinding::key(Key::W), InputBinding::key(Key::S)}}};
    SettingsPage page(desk, "Input");
    const std::vector<int> key = {0, 1};
    const auto pick = [&](const char* item) {
        page.press(page.idOf("###key", key));
        ImGuiID id = 0;
        page.among(key, [&] {
            if (!ImGui::BeginPopup("##binding")) return;
            id = ImGui::GetID(item);
            ImGui::EndPopup();
        });
        REQUIRE(id != 0);
        page.press(id);
    };
    const auto bound = [&] { return desk.ec.frame.input.bindings("Move/Forward"); };

    pick("Pushes Below Zero");
    REQUIRE(bound().size() == 2u);
    CHECK(bound()[1] == InputBinding::key(Key::S, -1.0f));
    CHECK(page.words().find("-S") != std::string::npos);
    REQUIRE(ProjectController::save(desk.ec.frame.project, desk.state));
    const nlohmann::json file = parseJson(readText(root / Project::FILE));
    CHECK(file["actions"]["Move/Forward"] == parseJson(R"(["W", {"bind": "S", "scale": -1}])"));

    pick("Remove");
    REQUIRE(bound().size() == 1u);
    CHECK(bound()[0].is(Key::W));
}

TEST("Enter in the field for a new action adds it, and a name that is taken is refused, with why on the grayed Add") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    SettingsPage page(desk, "Input");
    const std::vector<InputAction>& actions = desk.ec.frame.project.actions;
    for (int time = 0; time < 2; ++time) {
        page.press(page.idOf("##newAction"));
        page.enter("Jump");
        REQUIRE(actions.size() == 1u);
        CHECK(actions[0].name == "Jump");
    }

    ImGuiID add = 0;
    ImRect  room;
    float font = 0.0f;
    page.among({}, [&] {
        add  = ImGui::GetID("Add");
        room = ImGui::GetCurrentWindow()->Rect();
        font = ImGui::GetFontSize();
    });
    const auto draw = [&] { page.panel.draw(desk.ec); };
    REQUIRE(walkTo(page.pointer, draw, room, font, [&] { return hoveredId() == add; }));
    CHECK(page.restedWords().find("'Jump' is taken") != std::string::npos);
}

TEST("a startup logo, its seconds and each picture of the loading screen say on hover what their fields are for, as every row of Project Settings does") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.ec.frame.project.splash         = {SplashEntry{}};
    desk.ec.frame.project.loading.scenes = {ScenePicture{}};
    const auto says = [&](const char* name, const std::vector<const char*>& tips) {
        SettingsPage page(desk, name);
        const std::string said = page.wordsOverLabels();
        for (const char* tip : tips) CHECK(said.find(tip) != std::string::npos);
    };
    says("Startup Logos", {
        Rows<SplashEntry>::infoOf<&SplashEntry::image>().tip,
        Rows<SplashEntry>::infoOf<&SplashEntry::seconds>().tip
    });
    says("Loading Screen", {
        Rows<LoadingScreen>::infoOf<&LoadingScreen::picture>().tip,
        Rows<ScenePicture>::infoOf<&ScenePicture::picture>().tip
    });
}

TEST("a scene picked for the loading screen that it lists already is not listed twice, and a toast says so") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    writeText(root / Roots::Folder::scenes / "harbor.json", "{}");
    SettingsPage page(desk, "Loading Screen");
    const char* refusal = "'scenes/harbor.json' is listed already";
    for (int time = 0; time < 2; ++time) {
        CHECK(!desk.said(refusal));
        page.press(page.idOf("+  Add Scene"));
        page.draw();
        // The only scene there is, which Enter in the picker's search takes.
        page.enter("");
        REQUIRE(desk.ec.frame.project.loading.scenes.size() == 1u);
    }
    CHECK(desk.said(refusal));
}

TEST("a font added on the Fonts page is listed once, however often it is picked, and its cross takes it off the list and out of the session") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::string title = "assets/fonts/title.ttf";
    addProjectFont(openCookingProject(), title);
    SettingsPage page(desk, "Fonts");
    const std::vector<std::string>& fonts = desk.ec.frame.project.fonts;
    const char* refusal = "'assets/fonts/title.ttf' is listed already";
    for (int time = 0; time < 2; ++time) {
        CHECK(!desk.said(refusal));
        page.press(page.idOf("+  Add Font"));
        page.draw();
        // The only font there is, which Enter in the picker's search takes.
        page.enter("");
        REQUIRE(fonts == std::vector<std::string>{title});
    }
    CHECK(desk.said(refusal));
    CHECK(uiFont(desk.resources(), title));

    page.press(page.idOf("remove", {0}));
    CHECK(fonts.empty());
    CHECK(!uiFont(desk.resources(), title));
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

TEST("the Loading Screen page of Project Settings says when the engine's own screen shows, lists each scene's own picture, says which scene or picture has no file, and its cross takes a scene off") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    LoadingScreen& loading = desk.ec.frame.project.loading;
    loading.scenes                               = {{"scenes/harbor.json", ""}};
    desk.state.project.saved                     = desk.ec.frame.project;
    desk.state.person.panels.showProjectSettings = true;
    Pointer pointer;
    ProjectSettingsPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID page = 0;
    pointer.frame([&] {
        draw();
        page = railRowId(PROJECT_SETTINGS_WINDOW, "Loading Screen");
    });
    ImGui::ActivateItemByID(page);
    pointer.frame(draw);

    std::string words;
    ImGuiID cross = 0;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        draw();
        words = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Begin(PROJECT_SETTINGS_WINDOW);
        ImGui::BeginChild("Loading Screen");
        ImGui::PushID(0);
        cross = ImGui::GetID("###remove");
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::End();
    });
    CHECK(words.find("None: the engine's own screen shows.") != std::string::npos);
    CHECK(words.find("scenes/harbor.json") != std::string::npos);
    CHECK(words.find("No file there: no scene loads with this picture.") != std::string::npos);

    ImGui::ActivateItemByID(cross);
    pointer.frame(draw);
    pointer.frame(draw);
    CHECK(loading.scenes.empty());
    CHECK(unsaved(desk.state, desk.ec.frame.project));
}

TEST("the Sound page of Project Settings lists the game's buses, and its cross takes one off, the default bus with it, as one step of undo that leaves the scene as saved as it was") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Project& project = desk.ec.frame.project;
    project.soundBuses                           = {"Effects", "Music"};
    project.defaultSoundBus                      = "Music";
    desk.state.project.saved                     = project;
    desk.state.person.panels.showProjectSettings = true;
    Pointer pointer;
    ProjectSettingsPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID page = 0;
    pointer.frame([&] {
        draw();
        page = railRowId(PROJECT_SETTINGS_WINDOW, "Sound");
    });
    ImGui::ActivateItemByID(page);
    pointer.frame(draw);

    std::string words;
    ImGuiID cross = 0;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        draw();
        words = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Begin(PROJECT_SETTINGS_WINDOW);
        ImGui::BeginChild("Sound");
        ImGui::PushID(1);
        cross = ImGui::GetID("###remove");
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::End();
    });
    CHECK(words.find("Effects") != std::string::npos);
    CHECK(words.find("Voice Limit") != std::string::npos);

    ImGui::ActivateItemByID(cross);
    pointer.frame(draw);
    pointer.frame(draw);
    CHECK(project.soundBuses == std::vector<std::string>{"Effects"});
    CHECK(project.defaultSoundBus.empty());
    CHECK(unsaved(desk.state, desk.ec.frame.project));

    CommandStack& history = desk.state.document.commands;
    CHECK(history.undoDepth() == 1u);
    CHECK(!history.isDirty());
    history.undo(desk.scene(), desk.state);
    CHECK(project.soundBuses == std::vector<std::string>{"Effects", "Music"});
    CHECK(project.defaultSoundBus == "Music");
    CHECK(!unsaved(desk.state, desk.ec.frame.project));
}

TEST("the cross at the end of a line of Project Settings can be pressed, beside a choice's value and a loading scene's Clear") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Project& project = desk.ec.frame.project;
    project.choices                              = {{"Crosshair"}};
    project.loading.scenes                       = {{"scenes/harbor.json", "assets/harbor.png"}};
    desk.state.person.panels.showProjectSettings = true;
    Pointer pointer;
    applyEditorTheme(1.0f);
    ProjectSettingsPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    for (const char* page : {"Game Choices", "Loading Screen"}) {
        ImGuiID row = 0;
        pointer.frame([&] {
            draw();
            row = railRowId(PROJECT_SETTINGS_WINDOW, page);
        });
        ImGui::ActivateItemByID(row);
        pointer.frame(draw);

        ImGuiID cross = 0;
        ImRect  room;
        float   font  = 0.0f;
        float   side  = 0.0f;
        pointer.frame([&] {
            draw();
            ImGui::Begin(PROJECT_SETTINGS_WINDOW);
            font = ImGui::GetFontSize();
            side = ImGui::GetFrameHeight();
            ImGui::BeginChild(page);
            ImGui::PushID(0);
            cross = ImGui::GetID("###remove");
            ImGui::PopID();
            room = ImGui::GetCurrentWindow()->Rect();
            ImGui::EndChild();
            ImGui::End();
        });
        REQUIRE(walkTo(pointer, draw, room, font, [&] { return hoveredId() == cross; }));
        CHECK(widthUnder(pointer, draw) >= side - 1.0f);
        for (const bool down : {true, false}) {
            pointer.button(down);
            pointer.frame(draw);
        }
    }
    CHECK(project.choices.empty());
    CHECK(project.loading.scenes.empty());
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

TEST("Preferences' Reset asks first, since undo does not reach it, and resets the page it is on alone") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.person.panels.showPreferences = true;
    Preferences& prefs = desk.state.person.prefs;
    const KeyBind own{Key::J, KEY_MOD_ALT};
    prefs.keybinds.duplicate = own;
    prefs.camera.moveSpeed   = 42.0f;
    Pointer pointer;
    PreferencesPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    const auto reset = [&](PreferencesPage page, ImGuiKey answer) {
        panel.show(page);
        ImGuiID button = 0;
        pointer.frame([&] {
            draw();
            ImGui::Begin(PREFERENCES_WINDOW);
            button = ImGui::GetID("Reset to Defaults");
            ImGui::End();
        });
        ImGui::ActivateItemByID(button);
        pointer.frame(draw);
        pointer.frame(draw);
        for (const bool down : {true, false}) {
            pointer.key(answer, down);
            pointer.frame(draw);
        }
    };

    reset(PreferencesPage::KeysAndMouse, ImGuiKey_Escape);
    CHECK(prefs.keybinds.duplicate == own);
    reset(PreferencesPage::KeysAndMouse, ImGuiKey_Enter);
    CHECK(prefs.keybinds.duplicate == EditorKeybinds{}.duplicate);
    CHECK(prefs.camera.moveSpeed == 42.0f);
    reset(PreferencesPage::Camera, ImGuiKey_Enter);
    CHECK(prefs.camera.moveSpeed == CameraSettings{}.moveSpeed);
}

TEST("the frame cap row keeps to its range, a step past the top too, and shows its whole number") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.person.prefs.fpsCap           = 990;
    desk.state.person.panels.showPreferences = true;
    Pointer pointer;
    applyEditorTheme(1.0f);
    PreferencesPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID display = 0;
    pointer.frame([&] {
        draw();
        display = railRowId(PREFERENCES_WINDOW, "Display");
    });
    ImGui::ActivateItemByID(display);
    pointer.frame(draw);
    ImGuiID field = 0;
    ImGuiID plus  = 0;
    ImRect  room;
    float   font  = 0.0f;
    float   least = 0.0f;
    pointer.frame([&] {
        draw();
        ImGui::Begin(PREFERENCES_WINDOW);
        font  = ImGui::GetFontSize();
        least = ImGui::CalcTextSize("1000").x + 2.0f * ImGui::GetStyle().FramePadding.x;
        ImGui::BeginChild("Display");
        room = ImGui::GetCurrentWindow()->Rect();
        ImGui::PushID("fpsCap");
        field = ImGui::GetID("##v");
        ImGui::PushID("##v");
        plus = ImGui::GetID("+");
        ImGui::PopID();
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::End();
    });
    REQUIRE(walkTo(pointer, draw, room, font, [&] { return hoveredId() == field; }));
    CHECK(widthUnder(pointer, draw) >= least);

    ImGui::ActivateItemByID(plus);
    pointer.frame(draw);
    CHECK(desk.state.person.prefs.fpsCap == 1000);
}

TEST("a typed frame cap counts once it is entered, and a step after the row's Reset to Default starts from the default") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.person.panels.showPreferences = true;
    const int& cap = desk.state.person.prefs.fpsCap;
    Pointer pointer;
    PreferencesPanel panel;
    panel.show(PreferencesPage::Display);
    const auto draw = [&] { panel.draw(desk.ec); };
    const auto onPage = [&](const std::function<void()>& look) {
        pointer.frame([&] {
            draw();
            ImGui::Begin(PREFERENCES_WINDOW);
            ImGui::BeginChild("Display");
            look();
            ImGui::EndChild();
            ImGui::End();
        });
    };
    ImGuiID field = 0;
    ImGuiID plus  = 0;
    onPage([&] {
        ImGui::PushID("fpsCap");
        field = ImGui::GetID("##v");
        ImGui::PushID("##v");
        plus = ImGui::GetID("+");
        ImGui::PopID();
        ImGui::PopID();
    });

    ImGui::ActivateItemByID(field);
    pointer.frame(draw);
    ImGui::GetIO().AddInputCharactersUTF8("5000");
    pointer.frame(draw);
    CHECK(cap == 0);
    for (const bool down : {true, false}) {
        pointer.key(ImGuiKey_Enter, down);
        pointer.frame(draw);
    }
    CHECK(cap == 1000);

    // As a right click on its label does.
    onPage([] {
        ImGui::PushID("FPS Cap");
        ImGui::OpenPopupEx(ImGui::GetID("##rowMenu"));
        ImGui::PopID();
    });
    ImGuiID reset = 0;
    onPage([&] {
        ImGui::PushID("FPS Cap");
        if (ImGui::BeginPopup("##rowMenu")) {
            reset = ImGui::GetID("Reset to Default");
            ImGui::EndPopup();
        }
        ImGui::PopID();
    });
    REQUIRE(reset != 0);
    ImGui::ActivateItemByID(reset);
    pointer.frame(draw);
    REQUIRE(cap == 0);
    ImGui::ActivateItemByID(plus);
    pointer.frame(draw);
    CHECK(cap == 30);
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

TEST("the editor's view starts with every kind of View > Show and the game's with none, and what is turned in one stays so in the other") {
    constexpr bool EDITOR = false, GAME = true;
    GizmoVisibility gizmos;
    for (const ShownKind& kind : SHOWN_KINDS) {
        CHECK(shows(gizmos, kind.category, EDITOR));
        CHECK(!shows(gizmos, kind.category, GAME));
    }

    toggle(gizmos, DebugCategory::Lights, EDITOR);
    toggle(gizmos, DebugCategory::Colliders, GAME);
    CHECK(!shows(gizmos, DebugCategory::Lights, EDITOR));
    CHECK(!shows(gizmos, DebugCategory::Lights, GAME));
    CHECK(shows(gizmos, DebugCategory::Colliders, EDITOR));
    CHECK(shows(gizmos, DebugCategory::Colliders, GAME));

    toggle(gizmos, DebugCategory::Lights, EDITOR);
    toggle(gizmos, DebugCategory::Colliders, GAME);
    CHECK(shows(gizmos, DebugCategory::Lights, EDITOR));
    CHECK(!shows(gizmos, DebugCategory::Colliders, GAME));
}

TEST("a project's file that has a switch for each kind, as an earlier build wrote it, opens with all of them on and its scenes as they were") {
    const std::filesystem::path root = openProject();
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    writeText(level, "{}");
    writeText(EditorSettings::pathFor(root), R"({ "version": 7, "gizmos": { "lights": true, "bounds": false }, "recentScenes": ["scenes/level.json"] })");
    ProjectView read;
    REQUIRE(EditorSettings::load(read));
    CHECK(read.gizmos.hidden.empty());
    CHECK(read.recentScenes == std::vector<std::string>{level});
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
