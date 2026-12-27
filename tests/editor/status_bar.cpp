// The status bar, through ImGui without a window.

#include <chrono>
#include <filesystem>
#include <functional>
#include <future>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include "actions/create_entity.h"
#include "activity.h"
#include "agent/agent_door.h"
#include "chrome/editor_status_bar.h"
#include "overlays/viewport_toolbar.h"
#include "panels/console/console_panel.h"
#include "session/asset/editor_cook.h"
#include "session/project/build_controller.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

// The agents' chip in the bar.
struct Seen {
    int         steps = 0;  ///< How wide it is, in steps of the pointer.
    std::string words;      ///< What its tip and the rest of the bar say. ImGui's log misses what the chip itself says.
};

Seen seeAgents(Pointer& pointer, const std::function<void()>& draw) {
    ImGuiID chip = 0;
    float middle = 0.0f;
    pointer.frame([&] {
        draw();
        ImGui::BeginChild("##Status");
        chip   = ImGui::GetID("##agents");
        middle = ImGui::GetWindowPos().y + EditorStatusBar::height() * 0.5f;
        ImGui::EndChild();
    });
    Seen seen;
    float over = 0.0f;
    for (float x = 0.0f; x < ImGui::GetIO().DisplaySize.x; x += 8.0f) {
        pointer.moveTo({x, middle});
        pointer.frame(draw);
        if (ImGui::GetCurrentContext()->HoveredId != chip) continue;
        over = x;
        ++seen.steps;
    }
    pointer.moveTo({over, middle});
    // A few long frames without movement last longer than the tooltip's delay.
    ImGui::GetIO().DeltaTime = 0.25f;
    for (int rest = 0; rest < 4; ++rest) {
        pointer.frame([&] {
            ImGui::LogToBuffer();
            draw();
            seen.words = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
    }
    return seen;
}

} // namespace

TEST("the status bar says what an agent did last until the person's next step, with how to take it back, and in a narrow bar that gives way first") {
    const std::filesystem::path project = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    desk.state.project.open             = true;
    desk.state.person.prefs.letAgentsIn = true;
    AgentDoor door([](const nlohmann::json&) { return AgentAnswer{}; });
    BuildController build;
    door.update(desk.ec, build);
    AgentCaller caller(project);
    std::future<AgentAnswer> answer = std::async(std::launch::async, [&] {
        return caller.call("helper", "edit", nlohmann::json::parse(R"({"title": "A bench by the wall", "changes": [{"make": "Empty"}]})"));
    });
    while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {
        desk.state.project.cook->update(desk.ec);
        door.update(desk.ec, build);
    }
    REQUIRE(!answer.get().refused);

    ConsolePanel console;
    Activity activity;
    Pointer pointer;
    const auto see = [&] { return seeAgents(pointer, [&] { EditorStatusBar::draw(desk.ec, console, activity, door); }); };
    const Seen worked = see();
    CHECK(worked.words.find("A bench by the wall") != std::string::npos);
    CHECK(worked.words.find("Undo (Ctrl+Z)") != std::string::npos);

    // Too little room for the title, and enough for all else.
    ImGui::GetIO().DisplaySize.x = 800.0f;
    const Seen narrow = see();
    CHECK(narrow.steps < worked.steps);
    CHECK(narrow.words.find(ViewportToolbar::hint(desk.state.person.tool)) != std::string::npos);

    ImGui::GetIO().DisplaySize.x = Pointer::WIDTH;
    EditorActions::createEntity(desk.ec, EditorActions::EntityKind::Empty, {});
    const Seen after = see();
    CHECK(after.steps < worked.steps);
    CHECK(after.words.find("A bench by the wall") == std::string::npos);
}
