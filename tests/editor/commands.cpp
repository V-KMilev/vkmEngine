// The action table: one rule for a command, wherever it is reached.

#include <cstddef>
#include <optional>

#include "actions/create_entity.h"
#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "actions/prefab_actions.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/hierarchy_operations.h"
#include "editor_state.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorActions::EntityKind;

TEST("Project Settings, asked for, comes to the front as every window asked for does, and waits for a project") {
    Bench bench;
    Desk& desk = bench.desk;
    // The start screen has no project, so no root to write settings to.
    CHECK(!runCommand(desk.ec, EditorCommand::ProjectSettings));
    CHECK(!desk.state.person.panels.showProjectSettings);

    desk.state.project.open = true;
    REQUIRE(runCommand(desk.ec, EditorCommand::ProjectSettings));
    CHECK(desk.state.person.panels.showProjectSettings);
    CHECK(desk.state.shell.requests.consume<EditorWindow>() == EditorWindow::ProjectSettings);
}

TEST("Save as Prefab keeps one rule, the Entity menu's and a row's: something picked, no session, no world opening") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    CHECK(!canRun(desk.ec, EditorCommand::SaveAsPrefab));

    // What is created is picked.
    EditorActions::createEntity(desk.ec, EntityKind::Empty);
    CHECK(canRun(desk.ec, EditorCommand::SaveAsPrefab));

    desk.ec.opening = true;
    CHECK(!canRun(desk.ec, EditorCommand::SaveAsPrefab));
    desk.ec.opening = false;

    desk.startPlay();
    CHECK(!canRun(desk.ec, EditorCommand::SaveAsPrefab));
    desk.stop();
}

TEST("a picked entity with a parent unparents by its row, one without offers none") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    const EntityId parent = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    CHECK(!canRun(desk.ec, EditorCommand::Unparent));

    EditorActions::createEntity(desk.ec, EntityKind::Empty, parent);
    REQUIRE(runCommand(desk.ec, EditorCommand::Unparent));
    CHECK(!canRun(desk.ec, EditorCommand::Unparent));
}

TEST("Unparent takes every picked entity to the top in one step, and is not offered for one that goes with its picked parent") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    const Scene& scene   = desk.scene();
    const EntityId stack = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    const EntityId left  = EditorActions::createEntity(desk.ec, EntityKind::Empty, stack);
    const EntityId right = EditorActions::createEntity(desk.ec, EntityKind::Empty, stack);
    desk.state.document.commands.endGesture();
    const size_t depth   = desk.state.document.commands.undoDepth();
    Selection& selection = desk.state.document.selection;

    selection.select(left);
    selection.add(right);
    REQUIRE(runCommand(desk.ec, EditorCommand::Unparent));
    CHECK(!HierarchyOperations::parentOf(scene, left));
    CHECK(!HierarchyOperations::parentOf(scene, right));
    CHECK(desk.state.document.commands.undoDepth() == depth + 1);

    EditorActions::undo(desk.scene(), desk.state);
    REQUIRE(HierarchyOperations::parentOf(scene, left) == stack);
    selection.select(stack);
    selection.add(left);
    CHECK(!canRun(desk.ec, EditorCommand::Unparent));
}

TEST("Unparent moves none of what is picked when a part of a prefab is among it, and says why") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    const Scene& scene   = desk.scene();
    const EntityId shelf = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    const EntityId book  = EditorActions::createEntity(desk.ec, EntityKind::Empty, shelf);
    const EntityId lamp  = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    EditorActions::createEntity(desk.ec, EntityKind::Empty, lamp);
    REQUIRE(EditorActions::saveAsPrefab(desk.ec, lamp));
    const EntityId bulb = scene.get<Hierarchy>(lamp).firstChild();
    REQUIRE(bulb);
    const size_t depth = desk.state.document.commands.undoDepth();

    desk.state.document.selection.select(book);
    desk.state.document.selection.add(bulb);
    REQUIRE(runCommand(desk.ec, EditorCommand::Unparent));
    CHECK(HierarchyOperations::parentOf(scene, book) == shelf);
    CHECK(HierarchyOperations::parentOf(scene, bulb) == lamp);
    CHECK(desk.state.document.commands.undoDepth() == depth);
    CHECK(desk.said("belongs to a prefab"));
}

TEST("the Console asked for on a view shows its row and comes forward on that view") {
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.person.panels.showAssets = false;
    showConsole(desk.state, ConsoleView::Build);
    CHECK(desk.state.person.panels.showAssets);
    CHECK(desk.state.shell.requests.consume<ConsoleView>() == ConsoleView::Build);
    CHECK(desk.state.shell.requests.consume<EditorWindow>() == EditorWindow::Console);
}

TEST("Reset Layout puts back the windows a first launch shows, the floating ones shut") {
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    Panels& shown = desk.state.person.panels;
    shown.showTerrain     = true;
    shown.showHierarchy   = false;
    shown.showPreferences = true;
    REQUIRE(runCommand(desk.ec, EditorCommand::ResetLayout));
    CHECK(desk.state.shell.requests.consume(Request::ResetLayout));
    CHECK(!shown.showTerrain);
    CHECK(shown.showHierarchy);
    CHECK(!shown.showPreferences);
}
