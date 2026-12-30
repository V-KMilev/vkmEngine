#define VKM_LOG_CATEGORY "PROJECT"

#include "host_boot.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "vkm_log/log_file.h"
#include "vkm_log/logger.h"
#include "vkm_platform/process/failure.h"
#include "vkm_platform/process/this_process.h"
#include "vkm_platform/threading/thread_pool.h"

#include "io/project/project.h"
#include "io/project/roots.h"
#include "build_stamp.h"

namespace Vkm::App {

namespace Roots = Engine::Roots;

namespace {

std::optional<Platform::FileLock> g_logClaim;  ///< Held as long as the program runs.

std::string withMark(const std::filesystem::path& name, const std::string& mark) {
    return name.stem().string() + "-" + mark + name.extension().string();
}

bool canLock(const std::filesystem::path& folder, const std::string& fileName) {
    const std::filesystem::path probe = folder / withMark(fileName, "claim-" + std::to_string(std::random_device{}()));
    const bool held = Platform::FileLock(probe).held();
    std::error_code ec;
    std::filesystem::remove(probe, ec);
    return held;
}

bool projectGivenInArgs(int argc, char** argv) {
    return argc > 1 && argv[1][0] != '-';
}

void openLog(const std::filesystem::path& folder, const std::string& program) {
    if (folder.empty() || program.empty()) {
        LOG_WARNING("This run has no folder or name for a log file; it logs to the console only");
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    LogClaim claim = claimLog(folder, program + ".log");
    g_logClaim = std::move(claim.lock);
    // If the file cannot be opened, the log itself says so and then writes only to the console.
    Log::open(folder / claim.name, program, Log::Level::Debug);
}

std::string buildLine(const char* name, const char* version, const char* commit) {
    char line[128];
    std::snprintf(line, sizeof(line), "%-12s %s @ %.8s", name, version, commit);
    return line;
}

// The backend logs the version of the graphics API itself.
std::vector<std::string> whatRuns(const Engine::Project& game) {
    std::vector<std::string> lines;
    if (!game.name.empty()) {
        lines.push_back(game.version.empty() ? game.name : game.name + " " + game.version);
    }
    lines.push_back(buildLine(VKM_ENGINE_NAME ":", VKM_ENGINE_VERSION, APP_COMMIT_HASH));
#define VKM_BUILD_LINE(name, version, commit) lines.push_back(buildLine(name ":", version, commit));
    VKM_LIBRARIES(VKM_BUILD_LINE)
#undef VKM_BUILD_LINE
    return lines;
}

std::optional<Engine::Project> bootHost(int argc, char** argv, const std::filesystem::path& ownLogs) {
    std::error_code ec;

    // From here on, so that a request to stop while the host starts ends the run at the first frame.
    Platform::listenForStop();

    // A windowed host that was started from a terminal prints there.
    Platform::attachParentConsole();

    const std::string program = programName(argc, argv);
    // Only the console can show this, because there is no log file yet.
    if (Roots::engineRoot().empty()) {
        LOG_FATAL(
            "%s finds no engine: no %s that reads beside it in '%s'. Build the engine again, or reinstall it",
            program.c_str(),
            VKM_ENGINE_FILE,
            Platform::executableDir().string().c_str()
        );
        return std::nullopt;
    }

    // Nothing can be logged to a file yet, because the log's folder depends on the project.
    std::filesystem::path root = Roots::packagedGame();
    const bool named = projectGivenInArgs(argc, argv);
    if (named) root = Engine::findProjectRoot(std::filesystem::absolute(argv[1], ec));
    Roots::setProjectRoot(root);

    // Before the log opens, because the project names the folder of a packaged game's logs. The errors of this read are only on the console.
    const std::optional<Engine::Project> game = root.empty() ? std::nullopt : Engine::loadProject(root);

    // A packaged game writes nothing into its own folder.
    std::filesystem::path logs = ownLogs;
    if (game) logs = Roots::isPackagedGame() ? Roots::playerLogs(game->playerFolderOrName()) : Roots::logs();
    openLog(logs, program);

    // So the log that a player sends says what ran, and the report of a crash does too.
    std::string about;
    for (const std::string& line : whatRuns(game.value_or(Engine::Project{}))) {
        LOG_INFO_C("BUILD", "%s", line.c_str());
        about += line + "\n";
    }
    if (!logs.empty()) Platform::reportCrashes(logs, about);

    // Only now is there a log for these errors.
    if (named && root.empty()) {
        LOG_ERROR("'%s' is not a project: it does not exist, or no %s is in it or above it", argv[1], Engine::Project::FILE);
        return std::nullopt;
    }
    if (!root.empty() && !game) {
        LOG_ERROR(
            "The project in '%s' does not open: its %s does not read",
            root.string().c_str(),
            Engine::Project::FILE
        );
        return std::nullopt;
    }
    return game.value_or(Engine::Project{});
}

void cannotRun(const std::string& program, const std::string& why) {
    const std::filesystem::path log = Log::filePath();
    Platform::showFailure(program, log.empty() ? why : why + "\n\nIts log says more: " + log.string());
}

int runShowingEscapes(const std::function<int()>& body, const std::string& shownAs) {
    std::string escaped;
    try {
        return body();
    } catch (const std::exception& e) {
        LOG_FATAL("Exception: %s", e.what());
        escaped = e.what();
    } catch (...) {
        LOG_FATAL("Unknown exception");
        escaped = "It stopped on an error it could not name";
    }
    if (!shownAs.empty()) cannotRun(shownAs, escaped);
    return EXIT_FAILURE;
}

int runToEnd(const std::function<int()>& body, const std::string& shownAs) {
    const int status = runShowingEscapes(body, shownAs);
    Platform::shutdownPool();
    return status;
}

} // namespace

std::string programName(int argc, char** argv) {
    return argc > 0 && argv[0] ? std::filesystem::path(argv[0]).stem().string() : std::string();
}

LogClaim claimLog(const std::filesystem::path& folder, const std::string& fileName) {
    std::string name = fileName;
    for (int n = 2;; ++n) {
        Platform::FileLock lock(folder / name);
        if (lock.held()) return {name, std::move(lock)};
        if (!canLock(folder, fileName)) return {fileName, std::nullopt};
        // Another host has it.
        name = withMark(fileName, std::to_string(n));
    }
}

int stoppedBeforeFrames(const HostRole& role, int status) {
    if (!role.shownAs.empty()) cannotRun(role.shownAs, "It cannot start.");
    return status;
}

int runProgram(
    int argc,
    char** argv,
    const HostRole& role,
    const std::function<int(Engine::Project)>& steps
) {
    return runToEnd([&] {
        std::optional<Engine::Project> project = bootHost(argc, argv, role.ownLogs);
        return project ? steps(std::move(*project)) : stoppedBeforeFrames(role, EXIT_FAILURE);
    }, role.shownAs);
}

int runCaught(const std::function<int()>& body) {
    return runToEnd(body, {});
}

int firstFlagIndex(int argc, char** argv) {
    return projectGivenInArgs(argc, argv) ? 2 : 1;
}

bool refuseExtraArgs(int argc, char** argv) {
    const int extra = firstFlagIndex(argc, argv);
    if (extra >= argc) return true;

    const std::string host = programName(argc, argv);
    LOG_ERROR(
        "%s takes a project directory and nothing else, and '%s' is neither",
        host.c_str(),
        argv[extra]
    );
    LOG_ERROR("Run it as: %s [project-directory]", host.c_str());
    return false;
}

} // namespace Vkm::App
