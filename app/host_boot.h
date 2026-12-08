#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "vkm_platform/process/file_lock.h"

#include "io/project/project.h"

#include "engine_app.h"

namespace Vkm::App {

/**
 * @brief The name of a host's log file, and the lock that keeps the name for this host while it runs.
 */
struct LogClaim {
    std::string                       name;
    std::optional<Platform::FileLock> lock;  ///< Empty when the folder takes no file or no lock.
};

/**
 * @brief Find a name for this host's log in @p folder that no other running host uses, and lock it.
 *
 * The first choice is @p fileName, then `<name>-2.log`, `<name>-3.log` and so on. The lock is released when the process ends, also when it crashes.
 *
 * @param folder   The folder of the log. It must exist.
 * @param fileName The name that the first host gets.
 * @return The name and its lock. If the folder takes no file or no lock, @p fileName without a lock.
 */
LogClaim claimLog(const std::filesystem::path& folder, const std::string& fileName);

/**
 * @brief The name of this program: the file name in argv[0] without its extension.
 *
 * @param argc The argc of main.
 * @param argv The argv of main.
 * @return The name. Empty when the system gave none.
 */
std::string programName(int argc, char** argv);

/// The words with which a host's messages say what it does with the world of its project.
struct PlayedWorld {
    const char* verb  = nullptr;  ///< "play" or "serve", as in "no world of its own to serve".
    const char* doing = nullptr;  ///< "playing" or "serving", as in "build the project before serving it".
};

/**
 * @brief How one program differs from the others in the steps that every host takes (runProgram, Host::start).
 */
struct HostRole {
    std::string                shownAs;                 ///< The name in the message to the user when the program cannot start or an exception ends it. Empty for a console program.
    std::filesystem::path      ownLogs;                 ///< The folder of its log when it runs without a project. Empty for none.
    std::optional<PlayedWorld> plays;                   ///< Empty for a host that does not play the world of its project. One that plays it loads the gameplay module and the project in Host::start().
    Shows                      shows = Shows::Nothing;
};

/**
 * @brief Tell the user of a windowed program that it cannot start, and where the log is.
 *
 * A console program does nothing, because its console shows the log.
 *
 * @param role   The program's role, with the name for the message (HostRole::shownAs).
 * @param status The exit status of the program.
 * @return @p status.
 */
int stoppedBeforeFrames(const HostRole& role, int status);

/**
 * @brief Run a program: first the steps that every host starts with (docs/app.md, "How a program starts"), then @p steps.
 *
 * At the end the thread pool is joined.
 *
 * @param argc  The argc of main.
 * @param argv  The argv of main. If argv[1] is not a flag, it names the project.
 * @param role  How this program differs from the others.
 * @param steps What the program does with the project.
 * @return What @p steps returns. It is EXIT_FAILURE, with the reason in the log, when there is no engine.json, argv[1] names no project, its project.json cannot be read, or @p steps threw.
 */
int runProgram(int argc, char** argv, const HostRole& role, const std::function<int(Engine::Project)>& steps);

/**
 * @brief Run @p body and log an exception from it as fatal, without the steps of runProgram().
 *
 * @return What @p body returns, or EXIT_FAILURE when it threw.
 */
int runCaught(const std::function<int()>& body);

/**
 * @brief The index of a host's own first flag in @p argv, after the project's directory if there is one.
 *
 * @param argc The argc of main.
 * @param argv The argv of main.
 * @return The index of the first argument that the host reads itself.
 */
int firstFlagIndex(int argc, char** argv);

/**
 * @brief Refuse every argument after the project's directory, for a host that has no flags.
 *
 * @param argc The argc of main.
 * @param argv The argv of main.
 * @return True when there is no such argument.
 */
bool refuseExtraArgs(int argc, char** argv);

} // namespace Vkm::App
