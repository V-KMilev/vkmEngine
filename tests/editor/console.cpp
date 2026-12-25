// The Console follows the log file that the logger writes.

#define VKM_LOG_CATEGORY "EDITOR"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "vkm_log/log_file.h"

#include "debug/error/engine_error_log.h"
#include "editor_state.h"
#include "io/project/roots.h"
#include "panels/console/console_panel.h"
#include "panels/console/log_tail.h"
#include "session/project/build_controller.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

std::uintmax_t logEnd() {
    Vkm::Log::flush();
    return std::filesystem::file_size(logPath());
}

bool poll(LogTail& tail) {
    Vkm::Log::flush();
    return tail.poll();
}

void append(const std::filesystem::path& file, const std::string& text) {
    std::ofstream(file, std::ios::binary | std::ios::app) << text;
}

} // namespace

TEST("the Console shows the lines written since the session began, as they are written") {
    LOG_WARNING("written before the editor opened");
    LogTail tail;
    tail.open(logPath(), logEnd());
    CHECK(!poll(tail));
    CHECK(tail.size() == 0);

    LOG_WARNING_C("PHYSICS", "a body has no mass");
    CHECK(poll(tail));
    REQUIRE(tail.size() == 1);
    CHECK(tail.line(0).text == "a body has no mass");
    CHECK(tail.line(0).category == "PHYSICS");
    CHECK(tail.line(0).level == Vkm::Log::Level::Warning);

    LOG_ERROR("a scene would not load");
    CHECK(poll(tail));
    REQUIRE(tail.size() == 2);
    CHECK(tail.line(1).category == "EDITOR");
    CHECK(tail.line(1).level == Vkm::Log::Level::Error);
    CHECK(!poll(tail));
}

TEST("a line said again at once is one line with its count, and the counts are by severity") {
    LogTail tail;
    tail.open(logPath(), logEnd());
    for (int i = 0; i < 3; ++i) LOG_WARNING("the device was lost");
    LOG_ERROR("the device was lost");
    LOG_WARNING("the device was lost");
    poll(tail);

    REQUIRE(tail.size() == 3);
    CHECK(tail.line(0).repeats == 3);
    CHECK(tail.line(1).repeats == 1);
    CHECK(tail.counts()[static_cast<size_t>(Vkm::Log::Level::Warning)] == 2);
    CHECK(tail.counts()[static_cast<size_t>(Vkm::Log::Level::Error)] == 1);
}

TEST("each line that comes while the log is scrolled up is counted, however many come in a frame, until its end is back in view") {
    Pointer pointer;
    ConsolePanel console;
    EngineErrorLog errors;
    BuildController build;
    const auto words = [&] {
        Vkm::Log::flush();
        console.poll();
        std::string text;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            console.draw(errors, build);
            text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return text;
    };
    const auto list = []() -> ImGuiWindow* {
        for (ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            if (std::string(window->Name).find("##lines") != std::string::npos) return window;
        }
        return nullptr;
    };
    const auto saysNew = [](const std::string& text) { return text.find(" new") != std::string::npos; };
    // More lines than the list can show. The first frames scroll to its end.
    for (int i = 0; i < 200; ++i) LOG_WARNING("a frame went by, %d", i);
    for (int frame = 0; frame < 3; ++frame) words();
    REQUIRE(list());
    REQUIRE(list()->ScrollMax.y > 0.0f);
    CHECK(!saysNew(words()));

    ImGui::SetScrollY(list(), 0.0f);
    words();
    for (int i = 0; i < 3; ++i) LOG_WARNING("a door opened, %d", i);
    CHECK(words().find("3 new") != std::string::npos);
    LOG_WARNING("a door shut");
    LOG_ERROR("a door jammed");
    CHECK(words().find("5 new") != std::string::npos);
    // No more lines came.
    CHECK(words().find("5 new") != std::string::npos);

    ImGui::SetScrollY(list(), list()->ScrollMax.y);
    words();
    CHECK(!saysNew(words()));
}

TEST("a log of any length is held whole, its first line and its last") {
    const std::filesystem::path file = scratch() / "long.log";
    constexpr int LINES = 100000;
    std::string written;
    for (int i = 0; i < LINES; ++i) {
        written += "[2026-11-11 10:00:00.000] [VKM-ENGINE] [RENDER] [INFO] " + std::to_string(i) + "\n";
    }
    writeText(file, written);
    LogTail tail;
    tail.open(file, 0);
    while (tail.poll()) {}
    REQUIRE(tail.size() == static_cast<size_t>(LINES));
    CHECK(tail.line(0).text == "0");
    CHECK(tail.line(LINES - 1).text == std::to_string(LINES - 1));
    CHECK(tail.line(LINES - 1).category == "RENDER");
}

TEST("a line half written waits for its end, and a log started again is read from its start") {
    const std::filesystem::path file = scratch() / "editor.log";
    writeText(file, "[2026-11-11 10:00:00.000] [VKM-ENGINE] [RENDER] [INFO] ready\n");
    LogTail tail;
    tail.open(file, 0);
    tail.poll();
    REQUIRE(tail.size() == 1);
    CHECK(tail.line(0).text == "ready");
    CHECK(tail.line(0).time == "2026-11-11 10:00:00.000");

    append(file, "[2026-11-11 10:00:01.000] [VKM-ENGINE] [RENDER] [WARNING] slow fr");
    CHECK(!tail.poll());
    append(file, "ame\n");
    CHECK(tail.poll());
    REQUIRE(tail.size() == 2);
    CHECK(tail.line(1).text == "slow frame");

    writeText(file, "plain words\n");
    tail.poll();
    REQUIRE(tail.size() == 3);
    CHECK(tail.line(2).text == "plain words");
    CHECK(tail.line(2).level == Vkm::Log::Level::Info);
}

TEST("in a narrow Console an error's message has most of the width, however long the name of what failed") {
    Pointer pointer;
    ConsolePanel console;
    BuildController build;
    EngineErrorLog errors;
    errors.push({"Scene", "prefab 'prefabs/street/lamp post with two arms.json'", "could not be opened"});
    console.show(ConsoleView::Errors);
    constexpr float WIDTH = 480.0f;
    for (int frame = 0; frame < 3; ++frame) {
        pointer.frame([&] {
            ImGui::BeginChild("narrow", ImVec2(WIDTH, 300.0f));
            console.draw(errors, build);
            ImGui::EndChild();
        });
    }
    ImGuiContext& g = *ImGui::GetCurrentContext();
    REQUIRE(g.Tables.GetAliveCount() == 1);
    const ImGuiTable* table = g.Tables.TryGetMapData(0);
    float message = 0.0f;
    for (int column = 0; column < table->ColumnsCount; ++column) {
        if (table->Columns[column].Flags & ImGuiTableColumnFlags_WidthStretch) message = table->Columns[column].WidthGiven;
    }
    CHECK(message > 0.5f * WIDTH);
}

TEST("in a narrow Console the bar over the log goes on in a second row, and nothing of it is past the panel's edge") {
    Pointer pointer;
    ConsolePanel console;
    BuildController build;
    EngineErrorLog errors;
    float past = 0.0f;
    pointer.frame([&] {
        ImGui::BeginChild("narrow", ImVec2(480.0f, 300.0f));
        console.draw(errors, build);
        const ImGuiWindow* view = ImGui::GetCurrentWindow();
        past = view->DC.CursorMaxPos.x - view->WorkRect.Max.x;
        ImGui::EndChild();
    });
    CHECK(past <= 1.0f);
}

TEST("in a narrow Console the line of a run begins with its command and ends with how the run went, however long the command") {
    REQUIRE(!Roots::vkmTool().empty());
    EditorState state;
    BuildController build;
    state.shell.requests.post(VkmRun{{"--help", "/home/someone/games/a long way down/from the root of the disk/harbor"}, {}, {}});
    build.update(state, {});
    const auto ended = [&] {
        build.update(state, {});
        return build.status() != BuildController::Status::Running;
    };
    WAIT_FOR(ended());
    REQUIRE(build.status() == BuildController::Status::Succeeded);

    Pointer pointer;
    ConsolePanel console;
    EngineErrorLog errors;
    console.show(ConsoleView::Build);
    std::string said;
    float past = 0.0f;
    pointer.frame([&] {
        ImGui::BeginChild("narrow", ImVec2(480.0f, 300.0f));
        ImGui::LogToBuffer();
        console.draw(errors, build);
        said = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        const ImGuiWindow* view = ImGui::GetCurrentWindow();
        past = view->DC.CursorMaxPos.x - view->WorkRect.Max.x;
        ImGui::EndChild();
    });
    // ImGui rounds the width of a text up to a whole pixel.
    CHECK(past <= 1.0f);
    CHECK(said.find("vkm --help") != std::string::npos);
    CHECK(said.find(" - done") != std::string::npos);
}
