// A packaged game, run as its player runs it: from its own folder, with no arguments.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <system_error>

#include <nlohmann/json.hpp>

#include "vkm_platform/process/child_process.h"

#include "io/json/json_file.h"
#include "io/project/project.h"
#include "io/project/roots.h"

#include "e2e/hosts.h"
#include "fixture/fixture.h"
#include "harness/check.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

// Only for the test below, which runs on POSIX.
#if !defined(_WIN32)

namespace {

int copiesIn(const std::filesystem::path& bin) {
    int copies = 0;
    std::error_code ec;
    for (const auto& file : std::filesystem::directory_iterator(bin, ec)) {
        copies += file.path().filename().string().find(".loaded.") != std::string::npos;
    }
    return copies;
}

std::string firstLines(const std::string& text, int count) {
    std::istringstream lines(text);
    std::string kept;
    std::string line;
    for (int i = 0; i < count && std::getline(lines, line); ++i) kept += line + "\n";
    return kept;
}

} // namespace

#endif

TEST("a packaged game keeps its settings, its keys and its log in the player's folder that it names, opens the log with its name and version, and writes nothing into its own") {
#if defined(_WIN32)
    skip("a copy of the runtime finds the engine's libraries only beside it, and this tree keeps them in its own bin/");
#else
    // Laid out as `vkm package` does it, with this tree's runtime and the fixture's module. This run needs nothing of engine/.
    const std::filesystem::path package = scratch() / "Tower Climb-0.3.0-linux-x64";
    const std::filesystem::path built   = VKM_TEST_HOST_DIR;
    const std::filesystem::path bin     = package / built.filename();
    const std::filesystem::path engine  = "../engine";
    std::filesystem::create_directories(bin);
    std::filesystem::create_directories(bin / engine);
    const char* project = R"({"name": "Tower Climb", "playerFolder": "Towers", "version": "0.3.0", "entryScene": "scenes/main.json"})";
    writeText(package / Project::FILE, project);
    nlohmann::json layout = parseJson(readText(built / VKM_ENGINE_FILE));
    layout["engine"]       = engine.generic_string();
    layout["engineCooked"] = (engine / Roots::Folder::cooked).generic_string();
    layout["project"]      = "..";
    writeText(bin / VKM_ENGINE_FILE, layout.dump(2));
    std::filesystem::copy_file(RUNTIME, bin / "Tower Climb");
    std::filesystem::copy_file(fixtureModule("game_v1"), bin / layout.value("module", std::string()));
    setenv("LD_LIBRARY_PATH", (built.string() + ":" + (built.parent_path() / "lib").string()).c_str(), 1);
    // The game renames a damaged one, which shows where it looks for them.
    const std::string own[] = {"settings.json", "controls.json"};
    for (const std::string& file : own) writeText(Roots::playerFile("Towers", file), "{ broken");
    // For the second the module takes to load, a copy of it would be in bin/.
    setenv("VKM_FIXTURE_LOAD_SECONDS", "1", 1);

    // With no display, the game fails at opening its window.
    noDisplay();
    Vkm::Platform::ChildProcess game;
    REQUIRE(game.start(bin / "Tower Climb", {}));
    int copies = 0;
    const auto ended = [&] {
        copies = std::max(copies, copiesIn(bin));
        return !game.running();
    };
    WAIT_FOR(ended());
    const std::string output = game.takeOutput();
    unsetenv("VKM_FIXTURE_LOAD_SECONDS");
    unsetenv("LD_LIBRARY_PATH");

    CHECK(copies == 0);
    CHECK(!std::filesystem::exists(package / Roots::Folder::logs));
    for (const std::string& file : own) CHECK(std::filesystem::exists(Roots::playerFile("Towers", file + ".damaged")));
    const char* state = std::getenv("XDG_STATE_HOME");
    REQUIRE(state != nullptr);
    const std::string log = readText(
        std::filesystem::path(state) / "Towers" / Roots::Folder::logs / "Tower Climb.log"
    );
    const std::string opening = firstLines(log, 2);
    CHECK(countIn(opening, "Tower Climb 0.3.0\n") == 1);
    CHECK(countIn(opening, std::string(VKM_ENGINE_NAME) + ": ") == 1);
    CHECK(countIn(log, "Loaded game module") == 1);
    if (countIn(opening, "Tower Climb 0.3.0\n") != 1) std::printf("%s\n%s", log.c_str(), output.c_str());
#endif
}
