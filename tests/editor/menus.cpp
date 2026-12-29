// The editor's menus and keys as a person uses them, through ImGui without a window.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>
#include <imgui_internal.h>

#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "core/host_chrome.h"
#include "ecs/component/scene/name.h"
#include "ecs/hierarchy_operations.h"
#include "io/project/roots.h"
#include "overlays/viewport_toolbar.h"
#include "panels/hierarchy_panel.h"
#include "panels/preferences_panel.h"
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
    Shell& shell = desk.state.shell;
    for (const Item& item : items) {
        bool& shown = desk.state.person.panels.*item.shown;
        shown = true;
        shell.behind.set(static_cast<size_t>(item.window));
        REQUIRE(runCommand(desk.ec, item.command));
        CHECK(shown);
        CHECK(shell.requests.consume<EditorWindow>() == item.window);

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
