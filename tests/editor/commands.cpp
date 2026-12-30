// The action table: one rule for a command, wherever it is reached.

#include <cstddef>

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

TEST("Unparent takes every picked entity to the top in one step, or none when a part of a prefab is among them") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    const Scene& scene   = desk.scene();
    const EntityId stack = EditorActions::createEntity(desk.ec, EntityKind::Empty, {});
    const EntityId left  = EditorActions::createEntity(desk.ec, EntityKind::Empty, {}, stack);
    const EntityId right = EditorActions::createEntity(desk.ec, EntityKind::Empty, {}, stack);
    const EntityId lamp  = EditorActions::createEntity(desk.ec, EntityKind::Empty, {});
    EditorActions::createEntity(desk.ec, EntityKind::Empty, {}, lamp);
    REQUIRE(EditorActions::saveAsPrefab(desk.ec, lamp));
    const EntityId bulb = scene.get<Hierarchy>(lamp).firstChild();
    REQUIRE(bulb);
    desk.state.document.commands.endGesture();
    const size_t depth   = desk.state.document.commands.undoDepth();
    Selection& selection = desk.state.document.selection;

    selection.select(left);
    selection.add(right);
    REQUIRE(runCommand(desk.ec, EditorCommand::Unparent));
    CHECK(!HierarchyOperations::parentOf(scene, left));
    CHECK(!HierarchyOperations::parentOf(scene, right));
    CHECK(desk.state.document.commands.undoDepth() == depth + 1);
    CHECK(!canRun(desk.ec, EditorCommand::Unparent));

    EditorActions::undo(desk.ec);
    REQUIRE(HierarchyOperations::parentOf(scene, left) == stack);
    selection.select(stack);
    selection.add(left);
    CHECK(!canRun(desk.ec, EditorCommand::Unparent));

    selection.select(left);
    selection.add(bulb);
    REQUIRE(runCommand(desk.ec, EditorCommand::Unparent));
    CHECK(HierarchyOperations::parentOf(scene, left) == stack);
    CHECK(HierarchyOperations::parentOf(scene, bulb) == lamp);
    CHECK(desk.state.document.commands.undoDepth() == depth);
    CHECK(desk.said("belongs to a prefab"));
}
