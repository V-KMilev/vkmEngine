// The Console follows the log file that the logger writes.

#define VKM_LOG_CATEGORY "EDITOR"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "vkm_log/log_file.h"

#include "debug/error/engine_error_log.h"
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

TEST("the Console's list follows new lines past a wide one and past a click on one, and its count of unseen ones leads down to them") {
    ConsolePanel console;
    EngineErrorLog errors;
    BuildController build;
    Pointer pointer;
    glm::vec2 last(0.0f);  // The middle of what was drawn last.
    const auto see = [&] {
        std::string words;
        // The list takes a new line's size, and scrolls, a frame after it.
        for (int i = 0; i < 4; ++i) {
            pointer.frame([&] {
                Vkm::Log::flush();
                console.poll();
                ImGui::LogToBuffer();
                ImGui::GetCurrentContext()->ItemUnclipByLog = false;  // Else it takes the lines out of sight too.
                console.draw(errors, build);
                words = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
                const ImVec2 from = ImGui::GetItemRectMin(), to = ImGui::GetItemRectMax();
                last = 0.5f * glm::vec2(from.x + to.x, from.y + to.y);
            });
        }
        return words;
    };
    const auto shows = [](const std::string& words, const char* text) { return words.find(text) != std::string::npos; };

    for (int i = 0; i < 100; ++i) LOG_WARNING("line %d", i);
    CHECK(shows(see(), "line 99"));
    LOG_WARNING("%s", std::string(400, 'w').c_str());
    see();
    LOG_WARNING("after the wide line");
    CHECK(shows(see(), "after the wide line"));
    // A click on a line opens its details, which make the list lower. The line stays under the pointer, so a second click takes the same one.
    pointer.moveTo({Pointer::WIDTH / 2.0f, Pointer::HEIGHT / 2.0f});
    see();
    const auto pick = [&] {
        pointer.button(true);
        see();
        pointer.button(false);
        const std::string words = see();
        return words.substr(words.rfind("line "));
    };
    const std::string picked = pick();
    CHECK(pick() == picked);
    LOG_WARNING("after the details");
    CHECK(shows(see(), "after the details"));

    ImGui::GetIO().AddMouseWheelEvent(0.0f, 5.0f);
    see();
    LOG_WARNING("the newest line");
    const std::string above = see();
    CHECK(!shows(above, "the newest line"));
    REQUIRE(shows(above, "1 new"));

    pointer.moveTo(last);
    see();
    pointer.button(true);
    see();
    pointer.button(false);
    const std::string below = see();
    CHECK(shows(below, "the newest line"));
    CHECK(!shows(below, "1 new"));
}

TEST("a build's lines are whole with the line ends of Windows, and a line that a program writes over again shows what it wrote last") {
    BuildController build;
    build.append("[1/2] main.cpp\r\nmain.cpp:4: error: odd\r\r\n 5%\r50%");
    CHECK(build.lines() == std::vector<std::string>{"[1/2] main.cpp", "main.cpp:4: error: odd"});
    CHECK(build.partial() == "50%");
    REQUIRE(build.progress());
    CHECK(build.progress()->total == 2);

    // Its end comes in two reads.
    build.append("\r");
    build.append("\n");
    CHECK(build.lines().back() == "50%");
}
