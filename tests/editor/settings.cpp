// Where the editor keeps its settings, and the two settings windows.

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "actions/component_actions.h"
#include "actions/editor_commands.h"
#include "base/reflect/reflect.h"
#include "core/clock.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/weather/weather_data.h"
#include "core/graphics.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "core/project_boot.h"
#include "ecs/settings/environment.h"
#include "editor_settings.h"
#include "input/editor_keybinds.h"
#include "io/asset/asset_names.h"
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
#include "system/weather/weather_system.h"
#include "ui/rows.h"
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

// All that @p draw shows in one frame.
std::string wordsOf(Pointer& pointer, const std::function<void()>& draw) {
    std::string words;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        draw();
        words = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    return words;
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
        return wordsOf(pointer, [&] { panel.draw(desk.ec); });
    }

    // words(), a tooltip's too: a few long frames without movement last longer than its delay.
    std::string restedWords() {
        ImGui::GetIO().DeltaTime = 0.25f;
        for (int rest = 0; rest < 3; ++rest) draw();
        return words();
    }

    Desk&                desk;
    const char*          name;
    Pointer              pointer;
    ProjectSettingsPanel panel;
};

} // namespace

TEST("a person's settings follow them into every project, and what a project shows comes back in that one alone") {
    const std::filesystem::path root = openProject("first");
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    const std::string gone  = (root / Roots::Folder::scenes / "gone.json").string();
    writeText(level, "{}");

    Bench bench;
    Desk& desk = bench.desk;
    ProjectView& shown = desk.state.project;
    shown.open              = true;
    shown.gizmos.hidden     = {DebugCategory::Lights, DebugCategory::Bounds};
    shown.gizmos.overGame   = {DebugCategory::Colliders};
    shown.display.mode      = RenderMode::Wireframe;
    shown.display.gridAxisX = false;
    shown.display.gridAxisY = true;
    shown.display.gridAxisZ = true;

    EditorViewpoint view;
    view.position = {1.0f, 2.0f, 3.0f};
    view.yaw      = 0.5f;

    shown.sceneViews["scenes/level.json"] = view;
    shown.sceneViews["scenes/gone.json"]  = view;
    shown.recentScenes                    = {level, gone};
    REQUIRE(runCommand(desk.ec, EditorCommand::ToggleGrid));

    Person& person = desk.state.person;
    person.prefs.camera.moveSpeed  = 25.0f;
    person.prefs.snapEnabled       = true;
    person.prefs.keybinds.playStop = KeyBind{Key::F7, KEY_MOD_SHIFT};
    person.panels.showTerrain      = true;
    person.panels.showHierarchy    = false;
    person.tool                    = EditorTool::Rotate;
    person.gizmoMode               = GizmoMode::World;
    person.recentProjects          = {"/somewhere/else"};
    person.recentCreated           = {"Point Light", "Cube"};
    REQUIRE(EditorSettings::save(desk.state));

    const std::filesystem::path kept = EditorSettings::pathFor(root);
    CHECK(std::filesystem::exists(kept));
    CHECK(kept.parent_path() == EditorSettings::folder() / "projects");
    CHECK(EditorSettings::pathFor(root / "") == kept);
    CHECK(EditorSettings::pathFor(root / Roots::Folder::scenes / "..") == kept);
    CHECK(keptFiles(root) == ProjectFiles{{"scenes/level.json", "{}"}});

    CHECK(EditorSettings::pathFor(openProject("second")) != kept);
    ProjectView other;
    CHECK(!EditorSettings::load(other));
    CHECK(other.gizmos.hidden.empty());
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

    Roots::setProjectRoot(root);
    const GizmoVisibility gizmos = shown.gizmos;
    shown      = {};
    shown.open = true;
    REQUIRE(EditorSettings::load(shown));
    CHECK(Reflect::same(shown.gizmos, gizmos));
    CHECK(shown.display.mode == RenderMode::Wireframe);
    CHECK(!shown.display.gridAxisY);
    REQUIRE(runCommand(desk.ec, EditorCommand::ToggleGrid));
    CHECK(!shown.display.gridAxisX);
    CHECK(shown.display.gridAxisY);
    CHECK(shown.display.gridAxisZ);
    // Only for the scenes that are still on the disk.
    CHECK(shown.recentScenes == std::vector<std::string>{level});
    REQUIRE(shown.sceneViews.count("scenes/level.json") == 1);
    CHECK(shown.sceneViews.count("scenes/gone.json") == 0);
    CHECK(shown.sceneViews["scenes/level.json"].position == view.position);
    CHECK(shown.sceneViews["scenes/level.json"].yaw == view.yaw);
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

TEST("a crash takes no settings: an opened project is among the recent ones at once, and Play writes the rest first") {
    const std::filesystem::path root = openProject();
    const std::string level = (root / Roots::Folder::scenes / "level.json").string();
    writeText(level, R"({"version": 1, "entities": []})");
    writeText(root / Project::FILE, R"({"name": "Harbor", "entryScene": "scenes/level.json"})");
    Bench bench;
    Desk& desk = bench.desk;
    ScriptModule module;
    REQUIRE(ProjectController::open(desk.ec, module, root.string(), ProjectController::OpenKind::Requested));
    Person opened;
    EditorSettings::loadUser(opened);
    REQUIRE(opened.recentProjects.size() == 1u);
    CHECK(std::filesystem::equivalent(opened.recentProjects[0], root));
    desk.ec.frame.sceneChange.update(desk.ec.frame);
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

TEST("a settings file of another version is refused whole, which is said once, and the next save writes it anew") {
    // It could mean something else, so none of it is used.
    writeText(EditorSettings::pathFor(openProject()), R"({ "version": 1, "gizmos": { "hidden": ["Colliders"] } })");
    ProjectView fresh;
    CHECK(!EditorSettings::load(fresh));
    CHECK(fresh.gizmos.hidden.empty());
    // The lit picture, with the ground's grid, which a game never draws.
    CHECK(fresh.display.mode == RenderMode::Lit);
    CHECK(fresh.display.gridAxisX);
    CHECK(!fresh.display.gridAxisY);
    CHECK(fresh.display.gridAxisZ);
    CHECK(countInLog("Editor settings is version 1") == 1);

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

TEST("an action added in Project Settings is bound to what is pressed next, in the session and once saved") {
    Bench bench;
    Desk& desk = bench.desk;
    const std::filesystem::path root = openProject();
    Project& project = desk.ec.frame.project;
    InputState& hand = bench.frame.device;
    SettingsPage page(desk, "Input");

    // The second time its name is taken.
    for (int time = 0; time < 2; ++time) {
        page.press(page.idOf("##newAction"));
        page.enter("Jump");
        REQUIRE(project.actions.size() == 1u);
        CHECK(project.actions[0].name == "Jump");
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

    const ImGuiID plus = page.idOf("###bind", {0});
    for (const Key key : {Key::S, Key::KeypadAdd}) {
        page.press(plus);
        hand.setKey(key, true);
        page.draw();
        hand.setKey(key, false);
    }
    page.press(plus);
    hand.setButton(MouseButton::Button4, true);
    page.draw();
    hand.setButton(MouseButton::Button4, false);

    // A click on a key opens its menu.
    const std::vector<int> firstKey = {0, 0};
    const auto pick = [&](const char* item) {
        page.press(page.idOf("###key", firstKey));
        ImGuiID id = 0;
        page.among(firstKey, [&] {
            if (!ImGui::BeginPopup("##binding")) return;
            id = ImGui::GetID(item);
            ImGui::EndPopup();
        });
        REQUIRE(id != 0);
        page.press(id);
    };
    const auto bound = [&] { return desk.ec.frame.input.bindings("Jump"); };
    pick("Pushes Below Zero");
    REQUIRE(bound().size() == 3u);
    CHECK(bound()[0] == InputBinding::key(Key::S, -1.0f));
    CHECK(bound()[1].is(Key::KeypadAdd));
    CHECK(bound()[2].is(MouseButton::Button4));
    CHECK(page.words().find("-S") != std::string::npos);

    CHECK(desk.state.project.unsaved(project));
    CHECK(!std::filesystem::exists(root / Project::FILE));
    desk.session.save(desk.ec.frame, desk.state);
    CHECK(!desk.state.project.unsaved(project));
    const nlohmann::json file = parseJson(readText(root / Project::FILE));
    CHECK(file["actions"]["Jump"] == parseJson(R"([{"bind": "S", "scale": -1}, "Keypad +", "Mouse 4"])"));
    const std::optional<Project> written = loadProject(root);
    REQUIRE(written);
    REQUIRE(written->actions.size() == 1);
    CHECK(written->actions[0].bindings == bound());

    pick("Remove");
    REQUIRE(bound().size() == 2u);
    CHECK(bound()[0].is(Key::KeypadAdd));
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

TEST("the weather that one sets in the editor is there at once while the game plays, with its ground, and so is the one that undo brings back") {
    Bench bench;
    Desk& desk = bench.desk;
    FrameContext& frame = desk.ec.frame;
    WeatherSystem system;
    system.update(frame);
    REQUIRE(frame.clock.isWorldPlayed());

    Environment edited = desk.scene().environment();
    edited.weather.set(WeatherPreset::Snow);
    EditorActions::setSceneValue(desk.ec, edited, "Edit Weather");
    system.update(frame);
    const WeatherData& weather = desk.scene().state<WeatherData>();
    CHECK(weather.now.snow == edited.weather.snow);
    CHECK(weather.ground.deep == edited.weather.snowDepth);

    desk.state.document.commands.undo(desk.scene(), desk.state);
    system.update(frame);
    CHECK(weather.now.snow == 0.0f);
    CHECK(weather.ground.isBare());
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

TEST("an image that is no strip is refused as the grading table, and a strip is taken, neither with a word on how the image is read elsewhere") {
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
    pick("dusk");
    CHECK(table == dusk);
    for (const std::string& image : {wall, dusk}) CHECK(!std::filesystem::exists(root / AssetName::settingsOf(image)));
}

TEST("a bus crossed off the Sound page goes with the default that names it, as one step that leaves the scene saved") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Project& project = desk.ec.frame.project;
    project.soundBuses      = {"Effects", "Music"};
    project.defaultSoundBus = "Music";
    SettingsPage page(desk, "Sound");
    const std::string words = page.words();
    CHECK(words.find("Effects") != std::string::npos);
    CHECK(words.find("Voice Limit") != std::string::npos);

    page.press(page.idOf("###remove", {1}));
    page.draw();
    CHECK(project.soundBuses == std::vector<std::string>{"Effects"});
    CHECK(project.defaultSoundBus.empty());
    CHECK(unsaved(desk.state, project));

    CommandStack& history = desk.state.document.commands;
    CHECK(history.undoDepth() == 1u);
    CHECK(!history.isDirty());
    history.undo(desk.scene(), desk.state);
    CHECK(project.soundBuses == std::vector<std::string>{"Effects", "Music"});
    CHECK(project.defaultSoundBus == "Music");
    CHECK(!unsaved(desk.state, project));
}

TEST("a game that gets a new name says at once that its players would start afresh, until the Player Folder has the old one") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Project& project = desk.ec.frame.project;
    project.name = "Tower Climb";
    SettingsPage page(desk, "Project");
    const auto says = [&](const char* words) { return page.words().find(words) != std::string::npos; };
    CHECK(!says("starts afresh"));

    project.name = "Tower Run";
    CHECK(says("stay in 'Tower Climb'"));
    project.playerFolder = "Tower Climb";
    CHECK(!says("starts afresh"));
    project.playerFolder = "???";
    CHECK(says("No folder can be named so"));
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

TEST("Preferences gives an agent of another window the server of the open project, says when it is copied, and without a project says to open one") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.person.panels.showPreferences = true;
    Pointer pointer;
    // In place of the clipboard of who runs the tests.
    std::string copied;
    ImGui::GetPlatformIO().Platform_ClipboardUserData  = &copied;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = [](ImGuiContext* context, const char* text) {
        *static_cast<std::string*>(context->PlatformIO.Platform_ClipboardUserData) = text;
    };
    PreferencesPanel panel;
    panel.show(PreferencesPage::Agents);
    const auto draw = [&] { panel.draw(desk.ec); };

    const std::string closed = wordsOf(pointer, draw);
    CHECK(closed.find("Open a project") != std::string::npos);
    CHECK(closed.find("mcpServers") == std::string::npos);

    desk.state.project.open = true;
    CHECK(wordsOf(pointer, draw).find("mcpServers") != std::string::npos);
    ImGuiID copy = 0;
    pointer.frame([&] {
        draw();
        ImGui::Begin(PREFERENCES_WINDOW);
        ImGui::BeginChild("AI Agents");
        copy = ImGui::GetID("###copy");
        ImGui::EndChild();
        ImGui::End();
    });
    ImGui::ActivateItemByID(copy);
    pointer.frame(draw);
    CHECK(parseJson(copied)["mcpServers"]["vkm"]["args"][1] == Roots::projectRoot().string());
    CHECK(wordsOf(pointer, draw).find("Copied") != std::string::npos);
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
