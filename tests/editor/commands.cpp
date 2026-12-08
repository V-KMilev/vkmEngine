// The action table: one rule for a command, wherever it is reached.

#include <optional>

#include "actions/create_entity.h"
#include "actions/editor_commands.h"
#include "editor_state.h"

#include "editor/desk.h"
#include "harness/check.h"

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

    const EntityId made = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    desk.state.document.selection.select(made);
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
    desk.state.document.selection.select(parent);
    CHECK(!canRun(desk.ec, EditorCommand::Unparent));

    const EntityId child = EditorActions::createEntity(desk.ec, EntityKind::Empty, parent);
    desk.state.document.selection.select(child);
    REQUIRE(runCommand(desk.ec, EditorCommand::Unparent));
    CHECK(!canRun(desk.ec, EditorCommand::Unparent));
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
