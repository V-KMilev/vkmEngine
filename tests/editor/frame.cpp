// What the editor draws around its panels: the top bar, the status bar and the toasts.

#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "actions/create_entity.h"
#include "activity.h"
#include "chrome/editor_menu_bar.h"
#include "chrome/editor_status_bar.h"
#include "chrome/playback_bar.h"
#include "chrome/toast_stack.h"
#include "core/clock.h"
#include "ecs/hierarchy_operations.h"
#include "panels/console/console_panel.h"
#include "session/project/build_controller.h"
#include "toasts.h"
#include "ui/style/editor_style.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using EditorActions::EntityKind;

TEST("the status bar says where the selection sits, each step up a click that selects it") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId room = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    const EntityId lamp = EditorActions::createEntity(desk.ec, EntityKind::Empty);
    HierarchyOperations::setParent(scene, lamp, room);
    desk.state.document.selection.select(lamp);

    // The step for the room, the lamp's parent, under the id the bar gives it inside its child window.
    Pointer pointer;
    ConsolePanel console;
    const Activity idle;
    ImGuiID roomStep = 0;
    const auto frame = [&] {
        pointer.frame([&] {
            EditorStatusBar::draw(desk.ec, console, idle);
            ImGui::BeginChild("##Status");
            ImGui::PushID(1);
            roomStep = ImGui::GetID("##step");
            ImGui::PopID();
            ImGui::EndChild();
        });
    };
    frame();
    ImGui::ActivateItemByID(roomStep);
    frame();
    frame();
    CHECK(desk.state.document.selection.active() == room);
    CHECK(desk.state.document.selection.entities().size() == 1);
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
