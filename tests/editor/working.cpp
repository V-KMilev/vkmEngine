// The editor at work in the background, through ImGui without a window.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "actions/create_entity.h"
#include "actions/editor_commands.h"
#include "activity.h"
#include "chrome/editor_status_bar.h"
#include "core/clock.h"
#include "input/editor_keybinds.h"
#include "panels/console/console_panel.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/async_load_queue.h"
#include "resource/resource_manager.h"
#include "session/project/build_controller.h"
#include "system/async_loader/async_loader_system.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorActions::EntityKind;

namespace {

using C = EditorCommand;

bool can(const Desk& desk, EditorCommand command) { return canRun(desk.ec, command); }

uint32_t leftAfterAFrame(Bench& bench, Activity& activity) {
    Clock& clock = bench.frame.clock;
    clock.requestStep(static_cast<int>(std::ceil(Activity::SHOWN_AFTER / clock.fixedStep())));
    clock.beginFrame();
    while (clock.consumeFixedStep()) {}
    activity.follow(bench.desk.ec.frame, 0);
    return activity.count() == 0 ? 0u : activity.begin()->total - activity.begin()->done;
}

} // namespace

TEST("while a world opens nothing acts on the one it replaces: saving, playing, undoing and deleting wait, and the panels still answer") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    const EntityId made = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    desk.state.document.selection.select(made);
    REQUIRE(can(desk, C::Save));
    REQUIRE(can(desk, C::Undo));

    desk.ec.opening = true;
    for (const EditorCommand command : {C::Save, C::NewScene, C::OpenScene, C::PlayStop, C::Undo, C::DeleteEntity,
                                        C::Duplicate, C::PasteEntity, C::SelectAll, C::Build, C::Frame,
                                        C::NewProject, C::OpenProject, C::ReloadCode, C::SaveAsPrefab}) {
        CHECK(!can(desk, command));
    }
    CHECK(can(desk, C::ShowConsole));
    CHECK(can(desk, C::OpenPreferences));
    CHECK(can(desk, C::ToggleHierarchy));

    desk.ec.opening = false;
    CHECK(can(desk, C::Save));
    CHECK(can(desk, C::DeleteEntity));
}

TEST("the work behind is said once it has gone on a moment, counted as it goes, and gone once it ends") {
    Activity activity;

    activity.update(4, 0, 0.1f);
    activity.update(3, 0, 0.1f);
    CHECK(activity.count() == 0);
    activity.update(2, 0, 0.15f);
    REQUIRE(activity.count() == 1);
    CHECK(activity.begin()->job == Activity::Job::Assets);
    CHECK(activity.begin()->done == 2);
    CHECK(activity.begin()->total == 4);

    // The total grows and the done count never falls. A second job is listed after the first.
    activity.update(5, 9, 0.2f);
    activity.update(5, 9, 0.2f);
    REQUIRE(activity.count() == 2);
    CHECK(activity.begin()->done == 2);
    CHECK(activity.begin()->total == 7);
    CHECK((activity.begin() + 1)->job == Activity::Job::Lighting);
    CHECK((activity.begin() + 1)->total == 9);

    // A job that ends is gone. The next one counts from zero and waits its moment again.
    activity.update(0, 9, 0.1f);
    REQUIRE(activity.count() == 1);
    CHECK(activity.begin()->job == Activity::Job::Lighting);
    activity.update(6, 9, 0.1f);
    CHECK(activity.count() == 1);
    activity.update(0, 0, 0.1f);
    CHECK(activity.count() == 0);
}

TEST("an asset that loads is work behind from the frame it is added, no other asset having changed, until it has landed") {
    Bench bench;
    ResourceManager& resources = bench.desk.resources();
    bench.frame.clock.setPaused(true);
    bench.frame.clock.beginFrame();
    Activity activity;
    const auto frame = [&] { return leftAfterAFrame(bench, activity); };
    resources.add(TextureAsset{}, "assets/textures/held.png");
    CHECK(frame() == 0u);

    TextureAsset texture;
    texture.loading = true;
    const TextureHandle coming = resources.add(std::move(texture), "assets/textures/coming.png");
    CHECK(frame() == 1u);
    MeshAsset mesh;
    mesh.loading = true;
    const MeshHandle second = resources.add(std::move(mesh), "assets/models/coming.glb:mesh0");
    CHECK(frame() == 2u);

    resources.edit(coming).loading = false;
    resources.commit(coming);
    CHECK(frame() == 1u);
    resources.edit(second).loading = false;
    resources.commit(second);
    CHECK(frame() == 0u);
}

TEST("an asset whose load fails is work behind until the loader gives it up, as one that lands") {
    Bench bench;
    ResourceManager& resources = bench.desk.resources();
    bench.frame.clock.setPaused(true);
    bench.frame.clock.beginFrame();
    Activity activity;
    TextureAsset texture;
    texture.loading = true;
    const TextureHandle coming = resources.add(std::move(texture), "assets/textures/unread.png");
    CHECK(leftAfterAFrame(bench, activity) == 1u);

    // A worker hands back an empty asset for a file that it could not read.
    resources.loads()->pushTexture({coming, resources.get(coming).uid(), TextureAsset{}});
    CHECK(!awaitAsyncLoads(resources));
    CHECK(!resources.get(coming).loading);
    CHECK(leftAfterAFrame(bench, activity) == 0u);
}

TEST("the status bar names the first work behind with its count, and a click on it lists every one") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Activity activity;
    activity.update(10, 4, 1.0f);
    activity.update(7, 4, 1.0f);
    REQUIRE(activity.count() == 2);

    Pointer pointer;
    ConsolePanel console;
    ImGuiID chip = 0;
    bool listed  = false;
    const auto frame = [&] {
        pointer.frame([&] {
            EditorStatusBar::draw(desk.ec, console, activity);
            ImGui::BeginChild("##Status");
            chip   = ImGui::GetID("##work");
            listed = ImGui::IsPopupOpen("##workList");
            ImGui::EndChild();
        });
    };
    frame();
    CHECK(!listed);
    ImGui::ActivateItemByID(chip);
    frame();
    frame();
    CHECK(listed);
}

TEST("a build's output is kept whole, its first line and its last") {
    BuildController build;
    std::string output;
    for (int line = 0; line < 20000; ++line) {
        output += (line == 3 ? std::string("error: the first") : "line " + std::to_string(line)) + "\n";
    }
    build.append(output);

    const std::vector<std::string>& lines = build.lines();
    REQUIRE(lines.size() == 20000u);
    CHECK(lines[3] == "error: the first");
    CHECK(lines.back() == "line 19999");
}

TEST("a build's count is read from the lines its run writes, and a line that states none is passed over") {
    const std::optional<BuildProgress> step = buildProgressOf("[12/31] Building CXX object CMakeFiles/game.dir/src/game.cpp.o");
    REQUIRE(step.has_value());
    CHECK(step->done == 12);
    CHECK(step->total == 31);
    CHECK(buildProgressOf("[31/31] Linking CXX shared library bin/libgame.so")->done == 31);

    for (const char* none : {"ninja: no work to do.", "", "[", "[12/31", "[12 / 31] x", "[5/3] x", "[1/0] x",
                             "[1234567890/2] x", "Building [3/4]"}) {
        CHECK(!buildProgressOf(none).has_value());
    }
}
