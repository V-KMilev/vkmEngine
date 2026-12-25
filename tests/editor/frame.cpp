// What the editor shows around its panels: the window's title, the top bar, the status bar and the toasts.

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "vkm_platform/time/frame_pacer.h"

#include "actions/create_entity.h"
#include "activity.h"
#include "chrome/editor_menu_bar.h"
#include "chrome/editor_status_bar.h"
#include "chrome/editor_system.h"
#include "chrome/playback_bar.h"
#include "chrome/toast_stack.h"
#include "core/clock.h"
#include "debug/error/engine_error_log.h"
#include "ecs/component/scene/name.h"
#include "ecs/hierarchy_operations.h"
#include "io/project/project.h"
#include "overlays/viewport_toolbar.h"
#include "panels/console/console_panel.h"
#include "session/project/build_controller.h"
#include "terrain_tool.h"
#include "toasts.h"
#include "ui/style/editor_style.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorActions::EntityKind;

TEST("the window is named for the engine until a project opens, then for the project and its scene, with a mark while a change is unsaved") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Project& project = desk.ec.frame.project;
    const std::string engine = VKM_ENGINE_NAME;
    CHECK(windowTitle(desk.state, project) == engine);

    project.name             = "Harbor";
    desk.state.project.saved = project;
    desk.state.project.open  = true;
    CHECK(windowTitle(desk.state, project) == "Harbor - untitled - " + engine);
    desk.state.document.path = "scenes/dock.json";
    CHECK(windowTitle(desk.state, project) == "Harbor - dock.json - " + engine);
    EditorActions::createEntity(desk.ec, EntityKind::Empty);
    CHECK(windowTitle(desk.state, project) == "Harbor - dock.json * - " + engine);
}

TEST("the toast of an error says what failed and what happened, a file of the project named from the project's root") {
    const std::filesystem::path root = openProject();
    const ErrorReport scene{"Scene", (root / "scenes/old/cellar.json").string(), "the scene did not load"};
    CHECK(errorToast(scene) == "scenes/old/cellar.json: the scene did not load");
    const ErrorReport behavior{"Behavior", "Lamplighter / onUpdate", "no lamp to light"};
    CHECK(errorToast(behavior) == "Lamplighter / onUpdate: no lamp to light");
}

TEST("the status bar says where the selection sits, each step up a click that selects it, and how many others are selected") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId room = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    const EntityId lamp = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    HierarchyOperations::setParent(scene, lamp, room);
    desk.state.document.selection.select(room);
    desk.state.document.selection.add(lamp);

    // The steps for the world and for the room, the lamp's parent, under the ids the bar gives them inside its child window.
    Pointer pointer;
    ConsolePanel console;
    const Activity idle;
    ImGuiID worldStep = 0;
    ImGuiID roomStep  = 0;
    std::string words;  // Of every frame since it was last cleared.
    const auto frame = [&] {
        pointer.frame([&] {
            ImGui::LogToBuffer();
            EditorStatusBar::draw(desk.ec, console, idle);
            words += ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
            ImGui::BeginChild("##Status");
            worldStep = ImGui::GetID("##world");
            ImGui::PushID(1);
            roomStep = ImGui::GetID("##step");
            ImGui::PopID();
            ImGui::EndChild();
        });
    };
    frame();
    CHECK(words.find("+1") != std::string::npos);
    ImGui::ActivateItemByID(roomStep);
    frame();
    frame();
    CHECK(desk.state.document.selection.active() == room);
    CHECK(desk.state.document.selection.entities().size() == 1);
    words.clear();
    ImGui::ActivateItemByID(worldStep);
    frame();
    frame();
    CHECK(desk.state.document.selection.world());
    // The room was selected alone, so no others are counted, in the frame of the click either.
    CHECK(words.find('+') == std::string::npos);
}

TEST("the selection's path in the status bar ends before the counts at the right: it leaves out entities from its top, and cuts the active one's name when that alone is too wide") {
    constexpr int LEVELS = 6;
    openProject();
    Bench bench;
    Desk& desk   = bench.desk;
    Scene& scene = desk.scene();
    std::vector<EntityId> joints;
    for (int level = 0; level < LEVELS; ++level) {
        const EntityId joint = EditorActions::createEntity(desk.ec, EntityKind::Empty);
        if (level > 0) HierarchyOperations::setParent(scene, joint, joints.back());
        joints.push_back(joint);
    }
    desk.state.document.selection.select(joints.back());
    desk.ec.frame.errors.push({"Scene", "harbor.json", "could not be opened"});

    Pointer pointer;
    ConsolePanel console;
    const Activity idle;
    // What the pointer meets on its way along the bar.
    struct Met {
        std::set<int> steps;           // By how far above the active entity they are.
        float         pathEnd = 0.0f;
        float         counts  = 0.0f;  // Where the errors begin.
    };
    const auto along = [&](float width, const std::string& name) {
        for (const EntityId joint : joints) scene.getOrAdd<Name>(joint) = makeName(name);
        ImGui::GetIO().DisplaySize.x = width;
        Met met;
        glm::vec2 at(0.0f);
        const auto look = [&] {
            EditorStatusBar::draw(desk.ec, console, idle);
            ImGui::BeginChild("##Status");
            at.y = ImGui::GetWindowPos().y + ImGui::GetTextLineHeight() * 0.5f;
            const ImGuiID over = ImGui::GetCurrentContext()->HoveredId;
            for (int level = 0; level < LEVELS; ++level) {
                ImGui::PushID(level);
                if (over == ImGui::GetID("##step")) {
                    met.steps.insert(level);
                    met.pathEnd = at.x;
                }
                ImGui::PopID();
            }
            if (over == ImGui::GetID("##errors") && met.counts == 0.0f) met.counts = at.x;
            ImGui::EndChild();
        };
        pointer.frame(look);
        for (; at.x < width; at.x += 4.0f) {
            pointer.moveTo(at);
            pointer.frame(look);
        }
        return met;
    };

    const Met whole = along(1280.0f, "arm");
    CHECK(whole.steps.size() == LEVELS);
    CHECK(whole.pathEnd < whole.counts);
    const Met part = along(1280.0f, std::string(40, 'a'));
    CHECK(part.steps.size() > 1);
    CHECK(part.steps.size() < LEVELS);
    CHECK(part.steps.count(0) == 1);
    CHECK(part.pathEnd < part.counts);
    const Met cut = along(400.0f, std::string(40, 'a'));
    CHECK(cut.steps == std::set<int>{0});
    CHECK(cut.pathEnd < cut.counts);
}

TEST("the status bar says what the tool does with a drag, but not while a terrain brush takes the drag") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.document.terrainTarget    = EditorActions::createEntity(desk.ec, EntityKind::Terrain);
    desk.state.person.panels.showTerrain = true;
    desk.state.person.tool               = EditorTool::Translate;
    Pointer pointer;
    ConsolePanel console;
    const Activity idle;
    const auto saysMove = [&] {
        std::string words;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            EditorStatusBar::draw(desk.ec, console, idle);
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return words.find(ViewportToolbar::hint(EditorTool::Translate)) != std::string::npos;
    };
    CHECK(saysMove());
    desk.state.shell.terrainTool.tool = TerrainTool::Raise;
    REQUIRE(terrainToolApplies(desk.ec));
    CHECK(!saysMove());
}

TEST("the status bar's frame rate is in the warning color when it is low, unless a cap holds it there") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Pointer pointer;
    ConsolePanel console;
    const Activity idle;
    // The clock has not run, so the rate is 0.
    const auto warnsUnder = [&](int cap) {
        desk.ec.frame.pacer.setRate(cap);
        ImU32 warning = 0;
        pointer.frame([&] {
            EditorStatusBar::draw(desk.ec, console, idle);
            warning = ImGui::GetColorU32(EditorStyle::WARNING);
        });
        for (const ImDrawList* list : ImGui::GetDrawData()->CmdLists) {
            for (const ImDrawVert& vertex : list->VtxBuffer) {
                if (vertex.col == warning) return true;
            }
        }
        return false;
    };
    CHECK(warnsUnder(0));
    CHECK(warnsUnder(60));
    CHECK(!warnsUnder(15));
}

TEST("a toast hangs centered from the view's head, no wider than its width and two lines at most") {
    Pointer pointer;
    Toasts toasts;
    const std::string wide = "Could not import " + std::string(60, 'x') + " " + std::string(200, 'y');
    toasts.push(ToastKind::Error, wide, std::nullopt, 600.0f);
    toasts.push(ToastKind::Info, "Saved", std::nullopt, 600.0f);
    const ImVec2 head(640.0f, 60.0f);
    float most = 0.0f;
    for (int i = 0; i < 3; ++i) {
        pointer.frame([&] {
            ToastStack::draw(toasts, 0.0f, head);
            // Three lines, the padding of each toast, and the gaps between the toasts and between their lines.
            const float pad   = EditorStyle::px(EditorStyle::PAD);
            const float tight = EditorStyle::px(EditorStyle::TIGHT);
            most = 3.0f * ImGui::GetTextLineHeight() + 4.0f * pad + 4.0f * tight;
        });
    }
    const ImGuiWindow* stack = ImGui::FindWindowByName("##Toasts");
    REQUIRE(stack != nullptr);
    CHECK_NEAR(stack->Pos.x + stack->Size.x * 0.5f, head.x, 1.0f);
    CHECK_NEAR(stack->Pos.y, head.y, 1.0f);
    CHECK(stack->Size.x <= EditorStyle::px(EditorStyle::TOAST_WIDTH));
    CHECK(stack->Size.y <= most);
}

TEST("the top bar's Play starts a session, and its controls keep one width in every state, saying none in words, nor does the status bar") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open = true;
    Pointer pointer;
    EditorMenuBar bar;
    BuildController build;
    ConsolePanel console;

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
    const auto width = [&] {
        float wide = 0.0f;
        frame([&] { wide = PlaybackBar::width(desk.ec); });
        return wide;
    };
    const float atRest = width();
    ImGuiID play = 0;
    frame([&] { play = ImGui::GetID("###sim"); });
    ImGui::ActivateItemByID(play);
    frame([] {});
    REQUIRE(desk.play.isPlaying());
    CHECK(width() == atRest);
    desk.ec.frame.clock.setPaused(true);
    CHECK(width() == atRest);
    desk.play.setEjected(true);
    CHECK(width() == atRest);

    desk.play.setEjected(false);
    desk.ec.frame.clock.setPaused(false);
    desk.ec.input.playing = true;
    const auto said = [&](const auto& draw) {
        std::string words;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            draw();
            words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return words;
    };
    const std::string top = said([&] {
        ImGui::Begin("Editor", nullptr, ImGuiWindowFlags_MenuBar);
        bar.draw(desk.ec, build);
        ImGui::End();
    });
    const Activity idle;
    const std::string status = said([&] { EditorStatusBar::draw(desk.ec, console, idle); });
    for (const std::string& words : {top, status}) {
        CHECK(words.find("Playing") == std::string::npos);
        CHECK(words.find("discarded") == std::string::npos);
    }
    desk.stop();
}
