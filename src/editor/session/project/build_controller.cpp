#define VKM_LOG_CATEGORY "EDITOR"

#include "session/project/build_controller.h"

#include <cstddef>
#include <system_error>
#include <utility>

#include "vkm_log/logger.h"

#include "editor_state.h"
#include "io/project/roots.h"

namespace fs = std::filesystem;

namespace Vkm::Engine {

namespace {

std::string typed(const std::string& word) {
    return word.find(' ') == std::string::npos ? word : "\"" + word + "\"";
}

} // namespace

std::optional<BuildProgress> buildProgressOf(std::string_view line) {
    const auto number = [&](size_t& at, uint32_t& out) {
        const size_t from = at;
        out = 0;
        while (at < line.size() && line[at] >= '0' && line[at] <= '9' && at - from < 9) {
            out = out * 10 + static_cast<uint32_t>(line[at] - '0');
            ++at;
        }
        return at > from;
    };
    BuildProgress progress;
    size_t at = 1;
    if (line.empty() || line[0] != '[' || !number(at, progress.done)) return std::nullopt;
    if (at >= line.size() || line[at] != '/') return std::nullopt;
    ++at;
    if (!number(at, progress.total) || at >= line.size() || line[at] != ']') return std::nullopt;
    if (progress.total == 0 || progress.done > progress.total) return std::nullopt;
    return progress;
}

void BuildController::run(EditorState& state, VkmRun asked) {
    const fs::path& vkm = Roots::vkmTool();
    m_lines.clear();
    m_partial.clear();
    m_progress.reset();
    m_run     = std::move(asked);
    m_command = "vkm";
    for (const std::string& word : m_run.words) m_command += " " + typed(word);
    ++m_runs;
    state.shell.toasts.dismiss(ConsoleView::Build);
    if (!m_run.quiet) showConsole(state, ConsoleView::Build);

    if (vkm.empty()) {
        m_lines.push_back("This engine has no vkm beside it to run.");
        m_status = Status::Failed;
        return;
    }
    LOG_INFO("Running %s", m_command.c_str());
    m_status = m_process.start(vkm, m_run.words) ? Status::Running : Status::Failed;
    append(m_process.takeOutput());
}

void BuildController::update(EditorState& state, const fs::path& modulePath) {
    if (m_status == Status::Succeeded && !m_run.opens.empty()) {
        state.shell.changes.request(WorldChange::OpenProject, std::exchange(m_run.opens, {}));
    }

    if (std::optional<VkmRun> asked = state.shell.requests.consume<VkmRun>()) {
        // Two runs could work on the same project at once.
        if (isBusy()) {
            // From here on the person waits for an agent's run too.
            if (std::exchange(m_run.quiet, false)) showConsole(state, ConsoleView::Build);
            state.shell.toasts.push(ToastKind::Warning, m_command + " is still running", ConsoleView::Build);
        } else {
            run(state, std::move(*asked));
        }
    }

    // vkm builds into the project's bin/, so an example whose module is in the engine's own build tree is not built. A project that opens while another run goes is looked at once that run has ended.
    if (state.project.open && !isBusy() && Roots::projectRoot() != m_checkedRoot) {
        m_checkedRoot = Roots::projectRoot();
        std::error_code ec;
        const bool buildable = fs::exists(m_checkedRoot / "CMakeLists.txt", ec)
            && modulePath.parent_path() == Roots::bin();
        const bool unbuilt = !modulePath.empty() && !fs::exists(modulePath, ec);
        if (buildable && unbuilt) run(state, {{"build", m_checkedRoot.string()}, {}, {}});
    }

    if (!isBusy()) return;
    append(m_process.takeOutput());
    const bool stopping = m_status == Status::Stopping;
    const bool going    = stopping
        ? m_stopping.wait_for(std::chrono::seconds(0)) != std::future_status::ready
        : m_process.running();
    if (going) return;

    append(m_process.takeOutput());
    if (!m_partial.empty()) append("\n");
    if (stopping) {
        m_status = Status::Stopped;
        m_lines.push_back("Stopped.");
        return;
    }
    const int code = m_process.exitCode();
    m_status  = code == 0 ? Status::Succeeded : Status::Failed;
    m_endedAt = std::chrono::steady_clock::now();
    if (code != 0) {
        const ToastKind kind = m_run.quiet ? ToastKind::Warning : ToastKind::Error;
        state.shell.toasts.push(kind, "vkm " + m_run.words.front() + " failed", ConsoleView::Build);
        return;
    }
    if (m_run.done.empty()) return;
    std::string answer = m_process.answer();
    while (!answer.empty() && (answer.back() == '\n' || answer.back() == '\r')) answer.pop_back();
    const std::string says = answer.empty() ? m_run.done : m_run.done + " " + answer;
    state.shell.toasts.push(ToastKind::Done, says, ConsoleView::Build);
}

void BuildController::stop() {
    if (m_status != Status::Running) return;
    m_status = Status::Stopping;
    // The program has seconds to end, which neither the frame nor a worker of the pool may wait.
    m_stopping = std::async(std::launch::async, [this] { m_process.stop(); });
}

bool BuildController::succeededWithin(double seconds) const {
    const std::chrono::duration<double> since = std::chrono::steady_clock::now() - m_endedAt;
    return m_status == Status::Succeeded && since.count() < seconds;
}

void BuildController::append(const std::string& text) {
    const auto returned = [this] { return !m_partial.empty() && m_partial.back() == '\r'; };
    for (const char c : text) {
        if (c == '\n') {
            // Windows ends a line with "\r\n".
            if (returned()) m_partial.pop_back();
            if (const std::optional<BuildProgress> at = buildProgressOf(m_partial)) m_progress = at;
            m_lines.push_back(std::move(m_partial));
            m_partial.clear();
        } else if (!returned()) {
            m_partial += c;
        } else if (c != '\r') {
            // A program that goes back to the start of its line writes over it.
            m_partial = c;
        }
    }
}

} // namespace Vkm::Engine
