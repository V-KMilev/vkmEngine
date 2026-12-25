#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "vkm_platform/process/child_process.h"

namespace Vkm::Engine {

struct EditorState;

/// How far a build has come, in the build tool's steps.
struct BuildProgress {
    uint32_t done  = 0;
    uint32_t total = 0;
};

/**
 * @brief Read the progress from a line of build output, such as "[12/31] Building ...".
 *
 * @param line One whole line.
 * @return None when the line does not give it.
 */
std::optional<BuildProgress> buildProgressOf(std::string_view line);

/**
 * @brief Runs `vkm` for the editor, and shows its output in the Console's Build view.
 *
 * A project opened without a built module is built once.
 */
class BuildController {
    public:
        /// How the last run ended, or that it is still going.
        enum class Status : uint8_t { Idle, Running, Stopping, Succeeded, Failed, Stopped };

        BuildController() = default;
        ~BuildController() = default;

        BuildController(const BuildController& other) = delete;
        BuildController& operator=(const BuildController& other) = delete;

        BuildController(BuildController && other) = delete;
        BuildController& operator=(BuildController && other) = delete;

    public:
        /**
         * @brief Start the run that was asked for (VkmRun), read the output of the running one, and say in a toast that it failed, or VkmRun::done.
         *
         * Call it every frame.
         *
         * @param state      Holds the request, the Console and the toasts.
         * @param modulePath The open project's gameplay module.
         */
        void update(EditorState& state, const std::filesystem::path& modulePath);

        /**
         * @brief Ask the current run to stop.
         *
         * Its status is Stopping until it has.
         */
        void stop();

        /**
         * @brief Whether the last run succeeded less than @p seconds ago.
         *
         * @param seconds How long after its end a success still counts.
         * @return False also while a run goes on.
         */
        bool succeededWithin(double seconds) const;

        Status status() const { return m_status; }

        /// The command of the last run, as it would be typed.
        const std::string& command() const { return m_command; }

        /// The lines that the run has written, oldest first.
        const std::vector<std::string>& lines() const { return m_lines; }

        /// The line that the run is still writing.
        const std::string& partial() const { return m_partial; }

        /// How many runs were started.
        uint32_t runs() const { return m_runs; }

        /**
         * @brief How far the build has come.
         *
         * None before the first line that says so.
         */
        const std::optional<BuildProgress>& progress() const { return m_progress; }

        /**
         * @brief Add output of the run.
         *
         * @param text The output, exactly as the program wrote it.
         */
        void append(const std::string& text);

    private:
        /// Whether a run goes on, or is stopping.
        bool busy() const { return m_status == Status::Running || m_status == Status::Stopping; }

        /**
         * @brief Run `vkm` with @p args.
         *
         * None may be busy().
         *
         * @param state        Shows the Console.
         * @param args         What follows `vkm` on the command line.
         * @param openWhenDone As VkmRun::opens.
         * @param doneSays     As VkmRun::done.
         */
        void run(
            EditorState& state,
            std::vector<std::string> args,
            std::string openWhenDone = {},
            std::string doneSays = {}
        );

    private:
        Platform::ChildProcess                m_process;
        std::future<void>                     m_stopping;      ///< Of the thread that waits for the stopped run to end.
        Status                                m_status = Status::Idle;
        std::string                           m_command;
        std::string                           m_openWhenDone;  ///< The project to open when the run succeeds. Empty when there is none.
        std::string                           m_doneSays;
        std::vector<std::string>              m_lines;
        std::string                           m_partial;
        std::optional<BuildProgress>          m_progress;
        std::filesystem::path                 m_checkedRoot;   ///< The last project that was checked for a missing module.
        uint32_t                              m_runs   = 0;
        std::chrono::steady_clock::time_point m_endedAt;
};

} // namespace Vkm::Engine
