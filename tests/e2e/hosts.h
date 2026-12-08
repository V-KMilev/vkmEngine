#pragma once

// Runs the engine's executables as a user runs them, but with no display to open a window on.

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "vkm_platform/process/child_process.h"

#include "harness/check.h"

namespace Vkm::Test {

/**
 * @brief How a run of a host ended.
 */
struct Ran {
    int         exit = -1;
    std::string output;  ///< What it wrote to stderr, its log lines included. What a tool answers on stdout is not kept.
};

// The hosts that this build made. Each path is the file of its target, so the build decides its name (cmake/host.cmake).
inline const std::filesystem::path COOK    = VKM_TEST_COOK;
inline const std::filesystem::path RUNTIME = VKM_TEST_RUNTIME;
inline const std::filesystem::path SERVER  = VKM_TEST_SERVER;

/// Takes the display away from the programs that this test starts, so a host that tries to open a window cannot.
inline void noDisplay() {
#if !defined(_WIN32)
    unsetenv("DISPLAY");
    unsetenv("WAYLAND_DISPLAY");
#endif
}

/// Run @p program with @p args to its end.
inline Ran runProgram(const std::filesystem::path& program, const std::vector<std::string>& args) {
    noDisplay();
    Vkm::Platform::ChildProcess process;
    Ran ran;
    if (!process.start(program, args)) {
        ran.output = process.takeOutput();
        return ran;
    }
    const auto ended = [&] {
        ran.output += process.takeOutput();
        return !process.running();
    };
    WAIT_FOR(ended());
    ran.output += process.takeOutput();
    ran.exit = process.exitCode();
    return ran;
}

/// How many times @p text occurs in @p output.
inline int countIn(const std::string& output, const std::string& text) {
    int    count = 0;
    size_t at    = output.find(text);
    while (at != std::string::npos) {
        ++count;
        at = output.find(text, at + text.size());
    }
    return count;
}

} // namespace Vkm::Test
