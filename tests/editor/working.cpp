// The editor at work in the background, through ImGui without a window.

#include <algorithm>
#include <initializer_list>

#include <imgui.h>
#include <imgui_internal.h>

#include "actions/create_entity.h"
#include "actions/editor_commands.h"
#include "input/editor_keybinds.h"
#include "resource/resource_manager.h"
#include "ui/editor_keys.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorActions::EntityKind;

namespace {

using C = EditorCommand;

bool can(const Desk& desk, EditorCommand command) { return canRun(desk.ec, command); }

} // namespace

TEST("while a world opens, no command and no key acts on the one it replaces, and the panels still answer") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    const EntityId made = EditorActions::createEntity(desk.ec, EntityKind::Empty, {});
    desk.state.document.selection.select(made);
    REQUIRE(can(desk, C::Save));
    REQUIRE(can(desk, C::Undo));
    REQUIRE(can(desk, C::Build));
    Pointer pointer;
    const auto builds = [&] {
        for (const bool down : {true, false}) {
            pointer.key(ImGuiMod_Ctrl, down);
            pointer.key(ImGuiKey_B, down);
            pointer.frame([&] { runEditorKeys(desk.ec, isPressed); });
        }
        return desk.state.shell.requests.consume<VkmRun>().has_value();
    };

    desk.ec.opening = true;
    for (const EditorCommand command : {C::Save, C::NewScene, C::OpenScene, C::PlayStop, C::Undo, C::DeleteEntity,
                                        C::Duplicate, C::PasteEntity, C::SelectAll, C::Build, C::Frame,
                                        C::NewProject, C::OpenProject, C::ReloadCode, C::SaveAsPrefab}) {
        CHECK(!can(desk, command));
    }
    CHECK(can(desk, C::ShowConsole));
    CHECK(can(desk, C::OpenPreferences));
    CHECK(can(desk, C::ToggleHierarchy));
    CHECK(!builds());

    desk.ec.opening = false;
    CHECK(builds());
    CHECK(can(desk, C::Save));
    CHECK(can(desk, C::DeleteEntity));
}
