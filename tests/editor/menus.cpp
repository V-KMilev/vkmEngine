// The editor's menus and keys as a person uses them, through ImGui without a window.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "chrome/editor_menu_bar.h"
#include "core/host_chrome.h"
#include "core/render_mode.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "entity_labels.h"
#include "io/project/roots.h"
#include "overlays/gizmo/shown_kinds.h"
#include "overlays/viewport_toolbar.h"
#include "panels/hierarchy_panel.h"
#include "panels/preferences_panel.h"
#include "session/project/build_controller.h"
#include "system/render/render_system.h"
#include "ui/create_menu.h"
#include "ui/editor_keys.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/lists.h"
#include "window_names.h"

#include "editor/desk.h"
#include "harness/backend.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// The middle of an entity's row in the Hierarchy that was drawn last, counted from the first one, under the World's row and its line.
glm::vec2 hierarchyRow(int row) {
    const ImGuiWindow* tree = nullptr;
    for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
        if (std::strstr(window->Name, "##Tree")) tree = window;
    }
    REQUIRE(tree != nullptr);
    const float tall = EditorStyle::px(EditorStyle::LIST_ROW);
    const ImVec2 top = tree->DC.CursorStartPos;
    return {top.x + 40.0f, top.y + tall * (1.5f + static_cast<float>(row)) + 1.0f};
}

} // namespace

TEST("the Hierarchy's + opens Create's picker on its search: a kind typed and given by Enter is made, and offered first next time") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Pointer pointer;
    HierarchyPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };

    ImGuiID plus = 0;
    pointer.frame([&] {
        draw();
        plus = ImGui::GetID("###create");
    });
    ImGui::ActivateItemByID(plus);
    pointer.frame(draw);
    pointer.frame(draw);

    // The search has the keyboard as the picker opens.
    const size_t before = desk.scene().entityCount();
    ImGui::GetIO().AddInputCharactersUTF8("point light");
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, true);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, false);
    pointer.frame(draw);
    REQUIRE(desk.scene().entityCount() == before + 1);
    CHECK(std::string(entityName(desk.scene(), desk.state.document.selection.active()).buf) == "Point Light");
    CHECK(desk.state.person.recentCreated == std::vector<std::string>{"Point Light"});
}

TEST("Create offers each kind under its section, the pickers at the root alone, and its recent picks first") {
    EditorState state;
    state.person.recentCreated = {"Cube", "Point Light", "A kind no longer made"};
    SectionedPicker root;
    CreateMenu::gather(root, state, false);
    const auto sectionOf = [&](const SectionedPicker& picker, const std::string& label) {
        for (const PickerItem& item : picker.items) {
            if (item.label == label) return std::string(picker.sections[static_cast<size_t>(item.section)]);
        }
        return std::string();
    };
    CHECK(sectionOf(root, "Point Light") == "Lights");
    CHECK(sectionOf(root, "Cube") == "Shapes");
    CHECK(sectionOf(root, "UI Button") == "UI");
    CHECK(sectionOf(root, "Prefab...") == "Basics");
    CHECK(sectionOf(root, "Import Model...") == "Basics");
    REQUIRE(root.recent.size() == 2);
    CHECK(root.items[static_cast<size_t>(root.recent[0])].label == "Cube");
    CHECK(root.items[static_cast<size_t>(root.recent[1])].label == "Point Light");

    // A prefab or a model is placed where the view looks, so neither is offered under a parent.
    SectionedPicker child;
    CreateMenu::gather(child, state, true);
    CHECK(sectionOf(child, "Cube") == "Shapes");
    CHECK(sectionOf(child, "Prefab...").empty());
    CHECK(sectionOf(child, "Import Model...").empty());
}

TEST("a Hierarchy row's menu stands its items the theme's spacing apart, not the rows' touching one") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId row = scene.createEntity();
    scene.add(row, Transform{});
    Pointer pointer;
    HierarchyPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    pointer.frame(draw);

    pointer.moveTo(hierarchyRow(0));
    pointer.frame(draw);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, true);
    pointer.frame(draw);
    ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, false);
    pointer.frame(draw);
    pointer.frame(draw);
    pointer.frame(draw);

    const ImGuiContext& g = *ImGui::GetCurrentContext();
    REQUIRE(!g.OpenPopupStack.empty());
    const ImGuiWindow* menu = g.OpenPopupStack.back().Window;
    REQUIRE(menu != nullptr);
    // Its name, then Rename, Create Child, Copy, Paste, Duplicate, Delete, Save as Prefab and Group, each one line with the spacing after it.
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    CHECK(spacing > 0.0f);
    CHECK(menu->ContentSize.y >= 9.0f * (ImGui::GetFontSize() + spacing) - spacing);
}

TEST("a selected row dragged in the Hierarchy takes the whole selection in the tree's order, one step, and any other row goes alone") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    Document& document = desk.state.document;
    const auto made = [&](EntityId parent) {
        const EntityId id = scene.createEntity();
        if (parent) HierarchyOperations::setParent(scene, id, parent);
        return id;
    };
    const auto below = [&](EntityId parent) {
        std::vector<EntityId> children;
        HierarchyOperations::forEachChild(scene, parent, [&](EntityId id) { children.push_back(id); });
        return children;
    };
    const EntityId stack = made({});
    const EntityId a     = made(stack);
    const EntityId b     = made(stack);
    const EntityId c     = made(stack);
    const EntityId d     = made(stack);
    const EntityId other = made({});
    document.openRows.insert(stack.slot());
    Pointer pointer;
    HierarchyPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    pointer.frame(draw);

    // From the middle of one row to another row, or to that row's upper edge.
    const auto drag = [&](int from, int to, bool edge) {
        const float up = edge ? EditorStyle::px(EditorStyle::LIST_ROW) * 0.4f : 0.0f;
        const glm::vec2 start = hierarchyRow(from);
        const glm::vec2 end   = hierarchyRow(to) - glm::vec2(0.0f, up);
        pointer.moveTo(start);
        pointer.frame(draw);
        pointer.button(true);
        pointer.frame(draw);
        pointer.moveTo(end);
        pointer.frame(draw);
        pointer.frame(draw);
        pointer.button(false);
        pointer.frame(draw);
        pointer.frame(draw);
        document.commands.endGesture();
    };
    const auto undone = [&] {
        EditorActions::undo(desk.ec);
        pointer.frame(draw);
        return below(stack) == std::vector<EntityId>{a, b, c, d};
    };

    // Picked from the bottom up, as Shift and a click on a higher row do.
    document.selection.select(c);
    document.selection.add(b);
    drag(2, 5, false);
    CHECK(below(other) == std::vector<EntityId>{b, c});
    CHECK(below(stack) == std::vector<EntityId>{a, d});
    CHECK(document.commands.undoDepth() == 1);
    CHECK(undone());

    drag(1, 5, false);
    CHECK(below(other) == std::vector<EntityId>{a});
    CHECK(undone());

    // In front of one that moves too, they gather where it stands.
    document.selection.select(a);
    document.selection.add(c);
    drag(1, 3, true);
    CHECK(below(stack) == std::vector<EntityId>{b, a, c, d});
    CHECK(undone());

    // Onto one that moves too, none moves.
    drag(1, 3, false);
    CHECK(below(stack) == std::vector<EntityId>{a, b, c, d});
    CHECK(desk.said("under itself"));
}

TEST("F2 renames the Hierarchy's active row, one that an arrow key stepped to, and not the row under the pointer") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const EntityId first  = scene.createEntity();
    const EntityId second = scene.createEntity();
    scene.add(first, makeName("First"));
    scene.add(second, makeName("Second"));
    Pointer pointer;
    HierarchyPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    const auto press = [&](ImGuiKey key) {
        pointer.key(key, true);
        pointer.frame(draw);
        pointer.key(key, false);
        pointer.frame(draw);
    };
    pointer.frame(draw);

    // The click gives the tree the keyboard, and the pointer stays on the first row.
    pointer.moveTo(hierarchyRow(0));
    pointer.frame(draw);
    pointer.button(true);
    pointer.frame(draw);
    pointer.button(false);
    pointer.frame(draw);
    press(ImGuiKey_DownArrow);
    REQUIRE(desk.state.document.selection.active() == second);

    press(RENAME_KEY);
    pointer.frame(draw);
    ImGui::GetIO().AddInputCharactersUTF8("Lamp");
    pointer.frame(draw);
    press(ImGuiKey_Enter);
    CHECK(std::string(scene.get<Name>(second).value) == "Lamp");
    CHECK(std::string(scene.get<Name>(first).value) == "First");
}

TEST("a name typed in the Hierarchy stays when another row is clicked, as one step, one left untouched makes none, and Escape gives it up") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    Scene& scene = desk.scene();
    const CommandStack& history = desk.state.document.commands;
    const EntityId named   = scene.createEntity();
    const EntityId unnamed = scene.createEntity();
    scene.add(named, makeName("First"));
    Pointer pointer;
    HierarchyPanel panel;
    const auto draw = [&] { panel.draw(desk.ec); };
    const auto press = [&](ImGuiKey key) {
        for (const bool down : {true, false}) {
            pointer.key(key, down);
            pointer.frame(draw);
        }
    };
    const auto click = [&](int row) {
        pointer.moveTo(hierarchyRow(row));
        pointer.frame(draw);
        for (const bool down : {true, false}) {
            pointer.button(down);
            pointer.frame(draw);
        }
    };
    const auto type = [&](const char* text) {
        press(RENAME_KEY);
        pointer.frame(draw);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        pointer.frame(draw);
    };
    pointer.frame(draw);

    click(0);
    type("Lamp");
    click(1);
    CHECK(std::string(scene.get<Name>(named).value) == "Lamp");
    CHECK(history.undoDepth() == 1u);
    REQUIRE(desk.state.document.selection.active() == unnamed);

    type("");
    click(0);
    CHECK(!scene.has<Name>(unnamed));
    REQUIRE(desk.state.document.selection.active() == named);

    type("Door");
    press(ImGuiKey_Escape);
    CHECK(std::string(scene.get<Name>(named).value) == "Lamp");
    CHECK(history.undoDepth() == 1u);
}

TEST("a panel shown from the Window menu comes forward in its island, and one hidden asks nothing") {
TEST("a panel behind another one comes forward from the Window menu, and only one in front is hidden") {
    struct Item {
        EditorCommand  command;
        EditorWindow   window;
        bool Panels::* shown;
    };
    const Item items[] = {
        {EditorCommand::ToggleHierarchy,      EditorWindow::Hierarchy,      &Panels::showHierarchy},
        {EditorCommand::ToggleInspector,      EditorWindow::Inspector,      &Panels::showInspector},
        {EditorCommand::ToggleAssets,         EditorWindow::Assets,         &Panels::showAssets},
        {EditorCommand::ToggleRenderSettings, EditorWindow::RenderSettings, &Panels::showRenderSettings},
        {EditorCommand::ToggleTerrain,        EditorWindow::Terrain,        &Panels::showTerrain},
    };
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    Panels& shown = desk.state.person.panels;
    shown.showTerrain = false;
    Shell& shell = desk.state.shell;
    for (const Item& item : items) {
        bool& shown = desk.state.person.panels.*item.shown;
        shown = true;
        shell.behind.set(static_cast<size_t>(item.window));
        REQUIRE(runCommand(desk.ec, item.command));
        CHECK(shown);
        CHECK(shell.requests.consume<EditorWindow>() == item.window);

    REQUIRE(runCommand(desk.ec, EditorCommand::ToggleTerrain));
    CHECK(shown.showTerrain);
    CHECK(desk.state.shell.requests.consume<EditorWindow>() == EditorWindow::Terrain);

    REQUIRE(runCommand(desk.ec, EditorCommand::ToggleInspector));
    CHECK(!shown.showInspector);
    CHECK(!desk.state.shell.requests.consume<EditorWindow>().has_value());
    REQUIRE(runCommand(desk.ec, EditorCommand::ToggleInspector));
    CHECK(desk.state.shell.requests.consume<EditorWindow>() == EditorWindow::Inspector);

    REQUIRE(runCommand(desk.ec, EditorCommand::ToggleRenderSettings));
    CHECK(shown.showRenderSettings);
    CHECK(desk.state.shell.requests.consume<EditorWindow>() == EditorWindow::RenderSettings);
    REQUIRE(runCommand(desk.ec, EditorCommand::ToggleRenderSettings));
    CHECK(!shown.showRenderSettings);
    CHECK(!desk.state.shell.requests.consume<EditorWindow>().has_value());
}

TEST("Help > Keys & Mouse opens Preferences on its page: the fixed controls, then the keys, Toggle Editor among those live in a session") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.project.open = true;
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

    ImGuiID help = 0;
    frame([&] { help = ImGui::GetID("Help"); });
    ImGui::ActivateItemByID(help);
    frame([] {});
    ImGuiID keys = 0;
    frame([&] {
        if (!ImGui::BeginMenu("Help")) return;
        keys = ImGui::GetID("Keys & Mouse");
        ImGui::EndMenu();
    });
    REQUIRE(keys != 0);
    ImGui::ActivateItemByID(keys);
    frame([] {});
    const std::optional<PreferencesPage> page = desk.state.shell.requests.consume<PreferencesPage>();
    REQUIRE(page == PreferencesPage::KeysAndMouse);
    CHECK(desk.state.person.panels.showPreferences);
    CHECK(desk.state.shell.requests.consume<EditorWindow>() == EditorWindow::Preferences);

    PreferencesPanel preferences;
    preferences.show(*page);
    std::string shown;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        preferences.draw(desk.ec);
        shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });

    for (const char* row : {
             "Right mouse drag",
             "Look; W A S D Q E fly, Left Shift faster",
             "Left Alt + Left mouse drag",
             "Middle mouse drag",
             "Alt + drag a gizmo handle",
             "Ctrl + drag a gizmo handle",
             "Shift with a terrain brush",
             "Ctrl + C in the Console",
             "Double-click an asset",
             "Drop a file on the editor",
             "Revert to Prefab, Remove Component",
             "Ctrl + click a number",
             "Ctrl + F in a panel",
             "Rename the Hierarchy's active row, or the loaded tile under the pointer",
             "Arrows in the Hierarchy"
         }) {
        CHECK(shown.find(row) != std::string::npos);
    }
    const size_t fixed   = shown.find("Mouse and fixed keys");
    const size_t play    = shown.find("Play (live during a session)");
    const size_t toggle  = shown.find("Toggle Editor");
    const size_t windows = shown.find("Windows & Panels");
    REQUIRE(fixed != std::string::npos);
    REQUIRE(play != std::string::npos);
    REQUIRE(windows != std::string::npos);
    CHECK(fixed < play);
    CHECK((toggle > play && toggle < windows));
}

TEST("About says the editor's window and its threads, which Preferences' Display page no longer prints") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.project.open = true;
    bench.render->setBackend(std::make_unique<BlankBackend>(), bench.frame.window.get());
    Pointer pointer;
    EditorMenuBar bar;
    BuildController build;
    const auto drawBar = [&] {
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
        bar.draw(desk.ec, build);
        ImGui::End();
    };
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

    ImGuiID help = 0;
    frame([&] { help = ImGui::GetID("Help"); });
    ImGui::ActivateItemByID(help);
    frame([] {});
    ImGuiID about = 0;
    frame([&] {
        if (!ImGui::BeginMenu("Help")) return;
        about = ImGui::GetID("About");
        ImGui::EndMenu();
    });
    REQUIRE(about != 0);
    ImGui::ActivateItemByID(about);
    frame([] {});

    const auto words = [&](const auto& draw) {
        std::string shown;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            draw();
            shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return shown;
    };
    const std::string told = words(drawBar);
    CHECK(told.find("Window:") != std::string::npos);
    CHECK(told.find(" x ") != std::string::npos);
    CHECK(told.find("Threads:") != std::string::npos);
    CHECK(told.find("workers") != std::string::npos);

    PreferencesPanel preferences;
    preferences.show(PreferencesPage::Display);
    desk.state.person.panels.showPreferences = true;
    const std::string display = words([&] { preferences.draw(desk.ec); });
    CHECK(display.find("UI Scale") != std::string::npos);
    CHECK(display.find("Worker threads") == std::string::npos);
    CHECK(display.find("Resolution") == std::string::npos);
}

TEST("the File menu does not say again that the scene is unsaved, as the top bar's dot does") {
    const std::filesystem::path root = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open  = true;
    desk.state.document.path = (root / Roots::Folder::scenes / "level.json").string();
    desk.state.document.commands.markChanged();
    REQUIRE(desk.state.document.commands.isDirty());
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
    std::string shown;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
        bar.draw(desk.ec, build);
        ImGui::End();
        shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    REQUIRE(shown.find("Save As...") != std::string::npos);
    CHECK(shown.find("level.json") == std::string::npos);
    CHECK(shown.find("(modified)") == std::string::npos);
}

TEST("while a world opens, Build, Package Game and Reload Code say so in the File menu, not that the engine has no vkm") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.project.open = true;
    desk.ec.opening         = true;
    Pointer pointer;
    EditorMenuBar bar;
    BuildController build;
    std::string words;
    const auto frame = [&](const auto& after) {
        pointer.frame([&] {
            ImGui::LogToBuffer();
            ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
            bar.draw(desk.ec, build);
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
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
    const auto hovered = [] { return ImGui::GetCurrentContext()->HoveredId; };
    for (const char* label : {"Build", "Package Game...", "Reload Code"}) {
        ImGuiID item = 0;
        ImRect  menu;
        float step = 0.0f;
        frame([&] {
            if (!ImGui::BeginMenu("File")) return;
            item = ImGui::GetID(label);
            menu = ImGui::GetCurrentWindow()->Rect();
            step = ImGui::GetFontSize() * 0.5f;
            ImGui::EndMenu();
        });
        REQUIRE(item != 0);
        for (float y = menu.Min.y; y < menu.Max.y && hovered() != item; y += step) {
            pointer.moveTo({menu.GetCenter().x, y});
            frame([] {});
        }
        REQUIRE(hovered() == item);
        // A few long frames without movement last longer than the tooltip's delay.
        ImGui::GetIO().DeltaTime = 0.25f;
        for (int rest = 0; rest < 4; ++rest) frame([] {});
        CHECK(words.find("The world is still opening") != std::string::npos);
        CHECK(words.find("no vkm") == std::string::npos);
        shell.behind.reset();
        REQUIRE(runCommand(desk.ec, item.command));
        CHECK(!shown);
        CHECK(!shell.requests.consume<EditorWindow>().has_value());
    }
}

TEST("a key keeps its menu item's rule: Build needs a project, and Preferences' key brings it forward, never closes it") {
    Bench bench;
    Desk& desk = bench.desk;
    REQUIRE(!Roots::vkmTool().empty());
    Pointer pointer;
    const auto strike = [&](ImGuiKey key) {
        pointer.key(ImGuiMod_Ctrl, true);
        pointer.key(key, true);
        pointer.frame([&] { runEditorKeys(desk.ec, isPressed); });
        pointer.key(key, false);
        pointer.key(ImGuiMod_Ctrl, false);
        pointer.frame([&] { runEditorKeys(desk.ec, isPressed); });
    };

    // The start screen has no project to build.
    strike(ImGuiKey_B);
    CHECK(!desk.state.shell.requests.consume<VkmRun>());
    desk.state.project.open = true;
    strike(ImGuiKey_B);
    CHECK(desk.state.shell.requests.consume<VkmRun>());

    // Preferences is open behind another window, so the key brings it forward instead of closing it.
    desk.state.person.panels.showPreferences = true;
    strike(ImGuiKey_Comma);
    CHECK(desk.state.person.panels.showPreferences);
    CHECK(desk.state.shell.requests.consume<EditorWindow>() == EditorWindow::Preferences);
}

TEST("a toggle's key held down flips it once, at the press") {
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    Pointer pointer;
    // Held longer than the key-repeat delay.
    pointer.key(ImGuiKey_Keypad5, true);
    int  flips = 0;
    bool was   = desk.ec.cameraController.isOrthographic();
    for (int frame = 0; frame < 40; ++frame) {
        pointer.frame([&] { runEditorKeys(desk.ec, isPressed); });
        const bool now = desk.ec.cameraController.isOrthographic();
        if (now != was) ++flips;
        was = now;
    }
    CHECK(flips == 1);
}

TEST("the grid's key hides the axes shown and brings the same ones back, the ground's when it hid none, and is rebound like any key") {
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    Pointer pointer;
    // Down for one frame and up for the next, as a person presses it.
    const auto strike = [&](ImGuiKey key) {
        pointer.key(key, true);
        pointer.frame([&] { runEditorKeys(desk.ec, isPressed); });
        pointer.key(key, false);
        pointer.frame([&] { runEditorKeys(desk.ec, isPressed); });
    };
    HostChrome::Display& grid = desk.state.project.display;
    grid.gridAxisX = true;
    grid.gridAxisY = true;
    grid.gridAxisZ = false;
    strike(ImGuiKey_G);
    CHECK(!grid.gridShown());
    strike(ImGuiKey_G);
    CHECK((grid.gridAxisX && grid.gridAxisY && !grid.gridAxisZ));

    // With no axis turned on, the key shows the editor's default grid, which is the ground's.
    grid.gridAxisX = false;
    grid.gridAxisY = false;
    strike(ImGuiKey_G);
    CHECK((grid.gridAxisX && !grid.gridAxisY && grid.gridAxisZ));

    desk.state.person.prefs.keybinds.toggleGrid = KeyBind{Vkm::Platform::Key::J, KEY_MOD_NONE};
    strike(ImGuiKey_G);
    CHECK(grid.gridShown());
    strike(ImGuiKey_J);
    CHECK(!grid.gridShown());
}

TEST("View > Shading picks the view's shading, the view bar's rows, reached while a session's game hides the bar") {
    Bench bench;
    Desk& desk = bench.desk;
    openProject();
    desk.state.project.open = true;
    Pointer pointer;
    EditorMenuBar bar;
    BuildController build;

    const auto frame = [&](const auto& inView) {
        pointer.frame([&] {
            ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
            bar.draw(desk.ec, build);
            if (ImGui::BeginMenuBar()) {
                if (ImGui::BeginMenu("View")) {
                    inView();
                    ImGui::EndMenu();
                }
                ImGui::EndMenuBar();
            }
            ImGui::End();
        });
    };

    ImGuiID view = 0;
    pointer.frame([&] {
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
        bar.draw(desk.ec, build);
        if (ImGui::BeginMenuBar()) {
            view = ImGui::GetID("View");
            ImGui::EndMenuBar();
        }
        ImGui::End();
    });
    ImGui::ActivateItemByID(view);
    frame([] {});
    ImGuiID shading = 0;
    frame([&] { shading = ImGui::GetID("Shading"); });
    ImGui::ActivateItemByID(shading);
    frame([] {});
    ImGuiID normals = 0;
    frame([&] {
        if (!ImGui::BeginMenu("Shading")) return;
        normals = ImGui::GetID("Normals");
        ImGui::EndMenu();
    });
    REQUIRE(normals != 0);
    ImGui::ActivateItemByID(normals);
    frame([] {});
    CHECK(desk.state.project.display.mode == RenderMode::Normals);
}

TEST("the view bar's Show opens the rows View > Show has: the grid's axes, every kind and All, which turns them on or off together") {
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    Pointer pointer;
    ViewportToolbar toolbar;
    const auto draw = [&] { toolbar.drawViewBar(desk.ec); };
    const auto inBar = [&](const auto& inside) {
        pointer.frame([&] {
            draw();
            ImGui::BeginChild("##ViewportViewBar");
            inside();
            ImGui::EndChild();
        });
    };

    ImGuiID show = 0;
    inBar([&] { show = ImGui::GetID("###show"); });
    ImGui::ActivateItemByID(show);
    pointer.frame(draw);

    // The rows, from ImGui's log, and the ids of two of them as the popup makes them.
    std::string rows;
    ImGuiID all    = 0;
    ImGuiID lights = 0;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        draw();
        rows = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::BeginChild("##ViewportViewBar");
        if (ImGui::BeginPopup("##Show")) {
            all    = ImGui::GetID("All");
            lights = ImGui::GetID("Lights");
            ImGui::EndPopup();
        }
        ImGui::EndChild();
    });
    for (const char* axis : {"X Axis", "Y Axis", "Z Axis"}) CHECK(rows.find(axis) != std::string::npos);
    for (const ShownKind& kind : SHOWN_KINDS) CHECK(rows.find(kind.label) != std::string::npos);

    // How many kinds show after a click on a row.
    const auto shownAfter = [&](ImGuiID row) {
        REQUIRE(row != 0);
        ImGui::ActivateItemByID(row);
        pointer.frame(draw);
        size_t shown = 0;
        for (const ShownKind& kind : SHOWN_KINDS) shown += shows(desk.state.project.gizmos, kind.category, false);
        return shown;
    };
    CHECK(shownAfter(lights) == std::size(SHOWN_KINDS) - 1);
    CHECK(!shows(desk.state.project.gizmos, DebugCategory::Lights, false));
    CHECK(shownAfter(all) == std::size(SHOWN_KINDS));
    CHECK(shownAfter(all) == 0u);
    CHECK(shownAfter(lights) == 1u);
    CHECK(shownAfter(all) == std::size(SHOWN_KINDS));
    bool open = false;
    inBar([&] { open = ImGui::IsPopupOpen("##Show"); });
    CHECK(open);
}
