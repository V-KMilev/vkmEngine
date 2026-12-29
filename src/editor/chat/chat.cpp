#define VKM_LOG_CATEGORY "CHAT"

#include "chat/chat.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <string_view>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"
#include "vkm_platform/process/child_process.h"
#include "vkm_platform/process/file_remove.h"

#include "agent/agent_tools.h"
#include "agent/mcp_server.h"
#include "base/reflect/reflect.h"
#include "chat/acp_session.h"
#include "chat/chat_text.h"
#include "chat/claude_code_session.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "editor_core_context.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/project/roots.h"
#include "terminal/terminal.h"

namespace fs = std::filesystem;

namespace Vkm::Engine {

// The file of the agents that the chat offers.
struct AgentList {
    std::vector<KnownAgent> agents;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::ChatChoice::Value)
    VKM_F(id)
    VKM_F(name)
    VKM_F(tip)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::ChatChoice)
    VKM_F(id)
    VKM_F(name)
    VKM_F(tip)
    VKM_F(values)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::KnownAgent)
    VKM_F(name)
    VKM_F(command)
    VKM_F(hooks)
    VKM_F(note)
    VKM_F(page)
    VKM_F(pageSays)
    VKM_F(setup)
    VKM_F(setupOnWindows)
    VKM_F(setupSays)
    VKM_F(choices)
VKM_REFLECT_END()

VKM_REFLECT_BEGIN(::Vkm::Engine::AgentList)
    VKM_F(agents)
VKM_REFLECT_END()

namespace Vkm::Engine {

namespace {

using nlohmann::json;
using Stage   = ChatSession::Stage;
using Seconds = std::chrono::duration<float>;

constexpr const char* AGENTS_FILE = "assets/engine/editor/chat_agents.json";

constexpr size_t LONGEST_LINE = 64 * 1024 * 1024;  ///< In bytes. A message with a picture has some MB at most, so what is longer never ends.
constexpr size_t MOST_ERRORS  = 2 * 1024;          ///< In bytes, of the words that say why an agent's program ended.
constexpr int    MOST_PLAIN   = 100;               ///< In lines without a message between them. A program that writes more of them is no agent.

constexpr Seconds LONGEST_FRAME{0.1f};  ///< Counts for the talk with Claude Code. After a longer one its hooks still need some frames to say what happened meanwhile.

// What Claude Code is started with, in EditorSettings::agentStarts().
constexpr const char* HOOKS_FILE = "-hooks.json";
constexpr const char* TOOLS_FILE = "-tools.json";

#if defined(_WIN32)
constexpr char        BETWEEN_FOLDERS = ';';
constexpr const char* ENDINGS[]       = {"", ".exe", ".cmd", ".bat"};
constexpr const char* HOME            = "USERPROFILE";
#else
constexpr char        BETWEEN_FOLDERS = ':';
constexpr const char* ENDINGS[]       = {""};
constexpr const char* HOME            = "HOME";
#endif

bool isProgram(const fs::path& file) {
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) return false;
#if defined(_WIN32)
    return file.has_extension();
#else
    return (fs::status(file, ec).permissions() & fs::perms::owner_exec) != fs::perms::none;
#endif
}

std::optional<fs::path> programIn(const fs::path& folder, const std::string& name) {
    for (const char* ending : ENDINGS) {
        const fs::path file = folder / (name + ending);
        if (isProgram(file)) return file;
    }
    return std::nullopt;
}

// As a shell finds it: a name with a folder is that file, and any other is in one of the folders of PATH. An installer may have put it into one that PATH does not have yet.
std::optional<fs::path> programCalled(const std::string& name) {
    if (fs::path(name).has_parent_path()) return programIn({}, name);
    const char* path = std::getenv("PATH");
    const char* home = std::getenv(HOME);
    std::string_view folders = path ? path : "";
    while (!folders.empty()) {
        const size_t end = folders.find(BETWEEN_FOLDERS);
        if (std::optional<fs::path> found = programIn(folders.substr(0, end), name)) return found;
        folders.remove_prefix(end == std::string_view::npos ? folders.size() : end + 1);
    }
    return home ? programIn(fs::path(home) / ".local" / "bin", name) : std::nullopt;
}

// The known agent with hooks whose program this is, or null.
const KnownAgent* claudeCode(const fs::path& program) {
    const std::vector<KnownAgent>& agents = knownAgents();
    const auto found = std::find_if(agents.begin(), agents.end(), [&](const KnownAgent& agent) {
        return agent.hooks && wordsOf(agent.command).front() == program.stem().string();
    });
    return found == agents.end() ? nullptr : &*found;
}

// Our own, and as the last one the folder @p more.
std::string foldersWith(const fs::path& more) {
    const char* ours = std::getenv("PATH");
    return (ours ? std::string(ours) + BETWEEN_FOLDERS : "") + more.string();
}

fs::path startFile(uint16_t door, const char* what) {
    const fs::path folder = EditorSettings::agentStarts();
    return folder.empty() ? folder : folder / (std::to_string(door) + what);
}

bool writeStart(const fs::path& file, json content) {
    return !file.empty() && writeJsonFile(file, content, "What Claude Code is started with");
}

bool isUnseen(const EditorState& state) {
    return !state.shell.editorVisible
        || !state.person.panels.showChat
        || state.shell.behind.test(static_cast<size_t>(EditorWindow::Chat));
}

} // namespace

const std::vector<KnownAgent>& knownAgents() {
    static const std::vector<KnownAgent> s_agents = [] {
        AgentList list;
        nlohmann::json read;
        const fs::path file = Roots::engineRoot() / AGENTS_FILE;
        if (readJsonFile(file, read, "The list of the chat's agents")) ReflectJson::fromJson(read, list, file.string());
#if defined(_WIN32)
        for (KnownAgent& agent : list.agents) {
            if (!agent.setupOnWindows.empty()) agent.setup = agent.setupOnWindows;
        }
#endif
        return list.agents;
    }();
    return s_agents;
}

const KnownAgent& knownAgent(const std::string& command) {
    const std::vector<KnownAgent>& agents = knownAgents();
    const auto found = std::find_if(agents.begin(), agents.end(), [&](const KnownAgent& agent) { return agent.command == command; });
    return found == agents.end() ? agents.back() : *found;
}

SetupUse setupUse(const KnownAgent& agent) {
    if (agent.setup.empty()) return SetupUse::None;
    const std::string program = wordsOf(agent.command).front();
    if (wordsOf(agent.setup).front() == program) return SetupUse::LogsIn;
    return programCalled(program) ? SetupUse::None : SetupUse::Installs;
}

std::vector<std::string> wordsOf(const std::string& command) {
    std::vector<std::string> words;
    std::string word;
    bool quoted = false;
    bool begun  = false;
    for (const char c : command) {
        if (c == '"') {
            quoted = !quoted;
            begun  = true;
        } else if (c == ' ' && !quoted) {
            if (begun) words.push_back(std::exchange(word, {}));
            begun = false;
        } else {
            word += c;
            begun = true;
        }
    }
    if (begun) words.push_back(word);
    return words;
}

Chat::Chat() = default;

Chat::~Chat() { end(); }

std::optional<Chat::Command> Chat::found(const std::string& command) {
    std::vector<std::string> words = wordsOf(command);
    if (words.empty()) {
        m_refusal = "Pick an agent, or give the command that starts one.";
        return std::nullopt;
    }
    const std::string name = words.front();
    words.erase(words.begin());
    std::optional<fs::path> program = programCalled(name);
    if (!program) {
        m_refusal = "The editor finds no program '" + name + "', which starts this agent. Install what it needs and start the editor again, or start the editor from a terminal that finds it.";
        return std::nullopt;
    }
    return Command{std::move(*program), std::move(words)};
}

void Chat::begin(const Command& command) {
    m_project = Roots::projectRoot();
    ++m_begun;
    // Not the whole command, as a person may have put a key into it.
    LOG_INFO("Starting a program for the chat: %s", command.program.string().c_str());
}

void Chat::start(EditorState& state, const std::string& command) {
    end();
    state.person.prefs.chatCommand = command;

    m_toOpen = found(command);
    if (!m_toOpen) return;
    begin(*m_toOpen);
    // Its tools have to know where the door is, which this opens in the next frame.
    state.person.prefs.letAgentsIn = true;
}

void Chat::prepare(EditorState& state, const KnownAgent& agent) {
    end();
    state.person.prefs.chatCommand = agent.command;

    const std::optional<Command> setup = found(agent.setup);
    if (!setup) return;
    begin(*setup);
    m_terminal = std::make_unique<Terminal>(TerminalProgram{setup->program, setup->args, m_project, {}});
    m_next     = agent.command;
}

ChatSession* Chat::session() {
    if (m_claude) return m_claude.get();
    return m_acp.get();
}

AgentAnswer Chat::hear(const json& event) { return m_claude ? m_claude->hear(event) : AgentAnswer{}; }

void Chat::update(EditorCoreContext& ec, uint16_t door) {
    m_ending.erase(std::remove_if(m_ending.begin(), m_ending.end(), [](const std::future<void>& one) {
        return one.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }), m_ending.end());
    if ((m_toOpen || session() || m_terminal) && m_project != Roots::projectRoot()) end();
    // While a world opens the door stays as it is. In any other frame it has opened, or cannot.
    if (m_toOpen && !ec.opening) open(door);
    if (session() && session()->stage() != Stage::Ended && door != m_door) {
        session()->end("Let Agents In was turned off, and without it no agent works in this project.");
        stopProgram();
    }

    if (m_process)       followAgent();
    else if (m_claude)   followClaudeCode(ec);
    else if (m_terminal) followSetup(ec.state);
    if (session())       tell(ec.state);
}

void Chat::open(uint16_t door) {
    const Command agent = *std::exchange(m_toOpen, std::nullopt);
    m_door = door;
    if (door == 0)                                                 m_refusal = "The agent did not start, as the editor cannot let it in. The log says why.";
    else if (const KnownAgent* claude = claudeCode(agent.program)) openClaudeCode(agent, claude->choices);
    else                                                           openAgent(agent);
}

void Chat::openAgent(const Command& agent) {
    m_process = std::make_unique<Platform::ChildProcess>();
    if (!m_process->converse(agent.program, agent.args, m_project)) {
        m_refusal = "'" + agent.program.filename().string() + "' did not start: " + m_process->takeOutput();
        LOG_ERROR("%s", m_refusal.c_str());
        m_process.reset();
        return;
    }
    m_acp = std::make_unique<AcpSession>(ChatPlace{m_project.string(), toolServer(m_door)}, [this](const std::string& line) {
        if (!m_deaf && !m_process->write(line + "\n")) m_deaf = true;
    });
}

void Chat::openClaudeCode(const Command& claude, const std::vector<ChatChoice>& offers) {
    const fs::path hooks    = startFile(m_door, HOOKS_FILE);
    const fs::path tools    = startFile(m_door, TOOLS_FILE);
    const ToolServer server = toolServer(m_door);
    // The program that has the tools is that of the hooks too.
    if (!writeStart(hooks, ClaudeCodeSession::settings(server.command, m_door)) || !writeStart(tools, toolServerConfig(server))) {
        m_refusal = "Claude Code did not start, as nothing would tell the chat what it does. The log says why.";
        return;
    }
    TerminalProgram program{claude.program, claude.args, m_project, {
        // The one that everybody gets otherwise takes the mouse, and leaves no line above.
        {"CLAUDE_CODE_DISABLE_ALTERNATE_SCREEN", "1"},
        // One arrow key leads into a list of all sessions otherwise, where one can be deleted.
        {"CLAUDE_CODE_DISABLE_AGENT_VIEW", "1"},
        // It leaves the signs ~~ around words that are struck out otherwise, as it does not know this terminal.
        {"CLAUDE_CODE_FORCE_STRIKETHROUGH", "1"},
        // Its status line finds our program there.
        {"PATH", foldersWith(fs::path(server.command).parent_path())},
        // Of the Claude Code that the editor may have been started from.
        {"CLAUDECODE", ""},
        {"CLAUDE_CODE_SSE_PORT", ""},
        {"CLAUDE_CODE_CHILD_SESSION", ""},
        {"CLAUDE_CODE_SESSION_ID", ""},
    }};
    for (const std::string& word : {std::string("--settings"), hooks.string(), std::string("--mcp-config"), tools.string()}) program.args.push_back(word);
    m_terminal = std::make_unique<Terminal>(program);
    m_claude   = std::make_unique<ClaudeCodeSession>([this](const std::string& keys) { m_terminal->write(keys); }, offers);
}

void Chat::followAgent() {
    // Before its last words are read, so none is lost.
    const bool runs = m_process->running();
    listen();
    std::string why;
    if (!runs)                             why = "The agent's program has ended, with the code " + std::to_string(m_process->exitCode()) + ".";
    else if (m_deaf)                       why = "The agent's program takes no more words from the editor.";
    else if (m_plain > MOST_PLAIN)         why = "This program writes no messages of the protocol. Is it an agent that speaks it?";
    else if (m_line.size() > LONGEST_LINE) why = "The agent's program wrote a line without an end.";
    if (!why.empty()) {
        if (!m_errors.empty()) why += "\n" + m_errors;
        LOG_ERROR("%s", why.c_str());
        m_acp->end(why);
    }
    if (m_acp->stage() == Stage::Ended) stopProgram();
}

void Chat::followClaudeCode(const EditorCoreContext& ec) {
    if (m_claude->stage() == Stage::Ended) return;
    m_drew |= m_terminal->update();
    if (!m_terminal->running()) {
        // What it wrote last stays to be read in its terminal.
        m_claude->end("Claude Code has ended.");
    } else if (!ec.opening) {
        // The door hears no hook while a world opens.
        m_claude->update(std::min(Seconds(ec.frame.clock.deltaTime()), LONGEST_FRAME), std::exchange(m_drew, false));
    }
}

void Chat::followSetup(EditorState& state) {
    m_terminal->update();
    if (m_terminal->running() || m_next.empty()) return;
    const std::string next = std::exchange(m_next, {});
    if (m_terminal->exitCode() == 0) start(state, next);
    else if (isUnseen(state))        state.shell.toasts.push(ToastKind::Info, "The AI Chat could not get the agent ready");
}

bool Chat::waitsForPerson() {
    const ChatSession* talk = session();
    return talk && talk->stage() != Stage::Ended && (talk->question() || talk->elsewhere());
}

void Chat::tell(EditorState& state) {
    const Stage stage  = session()->stage();
    const bool waits   = waitsForPerson();
    const bool answers = stage == Stage::Answering || stage == Stage::Stopping;
    const bool unseen  = isUnseen(state);
    const auto& said   = session()->entries();
    const bool failed  = !said.empty() && said.back().kind == ChatEntry::Kind::Fault;
    if (unseen && waits && !m_asks)      state.shell.toasts.push(ToastKind::Info, "The agent in the AI Chat waits for your answer");
    if (unseen && m_answers && !answers) state.shell.toasts.push(ToastKind::Info, failed ? "The agent in the AI Chat could not go on" : "The agent in the AI Chat is done");
    m_asks    = waits;
    m_answers = answers;
}

std::string Chat::lastError() const {
    const std::vector<std::string_view> lines = linesOf(m_errors);
    return lines.empty() ? std::string() : std::string(lines.back());
}

void Chat::end() {
    m_toOpen.reset();
    m_acp.reset();
    m_claude.reset();
    m_refusal.clear();
    m_line.clear();
    m_errors.clear();
    m_next.clear();
    m_plain   = 0;
    m_deaf    = false;
    m_drew    = false;
    m_asks    = false;
    m_answers = false;
    stopProgram();
}

void Chat::stopProgram() {
    // The program has seconds to end, which the frame cannot wait.
    if (m_process)  m_ending.push_back(std::async(std::launch::async, [process = std::move(m_process)]() mutable { process.reset(); }));
    if (m_terminal) m_ending.push_back(std::async(std::launch::async, [terminal = std::move(m_terminal)]() mutable { terminal.reset(); }));
    if (m_door == 0) return;
    for (const char* what : {HOOKS_FILE, TOOLS_FILE}) {
        std::error_code ec;
        Platform::removeFile(startFile(m_door, what), ec);
        if (ec) LOG_WARNING("'%s' could not be deleted: %s", startFile(m_door, what).string().c_str(), ec.message().c_str());
    }
    m_door = 0;
}

void Chat::listen() {
    m_errors += m_process->takeOutput();
    m_line   += m_process->takeAnswer();
    size_t from = 0;
    for (size_t end = m_line.find('\n'); end != std::string::npos && m_plain <= MOST_PLAIN; end = m_line.find('\n', from)) {
        if (m_line[from] == '{') {
            m_acp->hear(m_line.substr(from, end - from));
            m_plain = 0;
        } else if (end > from) {
            // Words for the person, such as how the program is called rightly.
            m_errors.append(m_line, from, end + 1 - from);
            ++m_plain;
        }
        from = end + 1;
    }
    m_line.erase(0, from);
    if (m_errors.size() > MOST_ERRORS) {
        const size_t kept = m_errors.size() - MOST_ERRORS;
        const size_t line = m_errors.find('\n', kept);
        m_errors.erase(0, line == std::string::npos ? kept : line + 1);
    }
}

} // namespace Vkm::Engine
