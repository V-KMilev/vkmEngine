#define VKM_LOG_CATEGORY "AGENT"

#include "agent/agent_door.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/log_file.h"
#include "vkm_log/logger.h"
#include "vkm_platform/process/file_remove.h"

#include "agent/game_tools.h"
#include "agent/json_rpc.h"
#include "base/reflect/reflect.h"
#include "editor_core_context.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/list_files.h"
#include "io/project/roots.h"
#include "session/asset/editor_cook.h"
#include "session/play_session.h"

namespace Vkm::Engine {

// A caller says the word, and the door answers with the greeting. After a crash another program can have the port, and it does not know the greeting.
struct DoorFile {
    std::string project;
    uint16_t    port = 0;
    std::string word;
    std::string greeting;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::DoorFile)
    VKM_F(project)
    VKM_F(port)
    VKM_F(word)
    VKM_F(greeting)
VKM_REFLECT_END()

namespace Vkm::Engine {

namespace {

using nlohmann::json;
using Time = std::chrono::steady_clock::time_point;

constexpr size_t LONGEST_LINE = 4 * 1024 * 1024;  ///< In bytes, of a call or an answer. Far more than either has: a picture is a few hundred KB.

constexpr std::chrono::milliseconds LOOK_EVERY{1};  ///< How often a caller looks whether the answer has come.

constexpr std::chrono::seconds LONGEST_CALL{50};     ///< Many agents give up on a call after a minute.
constexpr std::chrono::seconds LONGEST_GREETING{5};  ///< The door greets in the editor's next frame, which can be a slow one. A caller that belongs to one editor waits for as long as that is there.

constexpr std::chrono::seconds LONGEST_LOOK{10};  ///< At the project's files, before a call goes on without them: a large new model takes longer.

constexpr const char* DOOR = "The door for AI agents";

// The keys of a call and of its answer.
constexpr const char* AGENT   = "agent";
constexpr const char* TOOL    = "tool";
constexpr const char* GIVEN   = "given";
constexpr const char* TEXT    = "text";
constexpr const char* REFUSED = "refused";
constexpr const char* PICTURE = "picture";
constexpr const char* EVENT   = "event";  ///< In place of the first three: what a hook of Claude Code was given.

constexpr const char* NO_EDITOR =
    "No editor has this project open and lets agents in. Ask the person to open the project, with 'vkm edit', "
    "and to turn on Preferences > AI Agents > Let Agents In. Then try again. 'manual' answers without it.";
constexpr const char* EDITOR_GONE = "The editor was closed, or the person sent you away. Ask them before you go on.";
constexpr const char* EDITOR_ODD  = "The editor that has this project open answers in another way than this program expects: they are of two versions of the engine. Ask the person.";

// 256 bits, which nobody guesses.
std::string newWord() {
    std::random_device random;
    std::string word;
    for (int part = 0; part < 8; ++part) {
        char hex[9];
        std::snprintf(hex, sizeof(hex), "%08x", random());
        word += hex;
    }
    return word;
}

// Before anything is in it, so nobody reads the word meanwhile.
bool makePrivate(const std::filesystem::path& folder) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (!ec) std::filesystem::permissions(folder, std::filesystem::perms::owner_all, ec);
    if (ec) LOG_ERROR("No AI agent can connect: the folder '%s' cannot be made private: %s", folder.string().c_str(), ec.message().c_str());
    return !ec;
}

std::filesystem::path fileOf(uint16_t port) { return EditorSettings::agentDoors() / (std::to_string(port) + ".json"); }

// The files of the doors, that of the editor opened last first.
std::vector<std::filesystem::path> doorFiles() {
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> dated;
    for (std::filesystem::path& file : listFiles(EditorSettings::agentDoors(), Walk::Folder).value_or(std::vector<std::filesystem::path>{})) {
        std::error_code ec;
        const auto written = std::filesystem::last_write_time(file, ec);
        if (!ec) dated.emplace_back(written, std::move(file));
    }
    std::sort(dated.rbegin(), dated.rend());
    std::vector<std::filesystem::path> files;
    for (auto& [written, file] : dated) files.push_back(std::move(file));
    return files;
}

// At the door of that file, if it is one of @p project or that is empty.
std::unique_ptr<Platform::LocalConnection> knock(const std::filesystem::path& file, const std::filesystem::path& project) {
    json read;
    DoorFile door;
    if (!readJsonFile(file, read, DOOR)) return nullptr;
    ReflectJson::fromJson(read, door, file.string());
    std::error_code ec;
    if (!project.empty() && !std::filesystem::equivalent(door.project, project, ec)) return nullptr;
    auto connection = Platform::LocalConnection::connect(door.port, door.word, LONGEST_LINE);
    const Time end  = std::chrono::steady_clock::now() + LONGEST_GREETING;
    while (connection && connection->isOpen() && (project.empty() || std::chrono::steady_clock::now() < end)) {
        if (const auto line = connection->receive()) return *line == door.greeting ? std::move(connection) : nullptr;
        std::this_thread::sleep_for(LOOK_EVERY);
    }
    return nullptr;
}

// Whenever the answer comes.
AgentAnswer withWords(AgentAnswer answer, const std::string& words) {
    if (answer.later) answer.later = [later = std::move(answer.later), words](AgentCall& now) { return withWords(later(now), words); };
    else              answer.text += words;
    return answer;
}

// The agent may have just written them.
std::string failingWords(const EditorCook& cook) {
    if (cook.failing().empty()) return {};
    std::string names;
    for (const std::string& name : cook.failing()) names += (names.empty() ? "" : ", ") + name;
    return "These assets of the scene do not cook: " + names + ". Read 'log' with level 'Error': it says why.\n";
}

AgentAnswer onceLooked(AgentCall& call, const AgentWork& work, const std::shared_ptr<bool>& looked, Time end) {
    if (*looked) return withWords(work(call), failingWords(*call.ec.state.project.cook));
    if (std::chrono::steady_clock::now() >= end) {
        return withWords(work(call), "The editor is still taking in the project's files, so one that you have just written may be missing here. Try again in a moment.\n");
    }
    return {{}, false, [work, looked, end](AgentCall& next) { return onceLooked(next, work, looked, end); }};
}

// An agent writes files with hands of its own, and calls a tool in the next moment. So the editor looks at the project's files before it does the work.
AgentAnswer afterLook(AgentCall& call, const AgentWork& work) {
    const auto looked = std::make_shared<bool>(false);
    EditorCook& cook  = *call.ec.state.project.cook;
    cook.look(call.ec);
    cook.post("telling an agent that its files are seen", [looked]() -> EditorCook::Completion {
        return [looked](EditorCoreContext&) { *looked = true; };
    });
    return onceLooked(call, work, looked, std::chrono::steady_clock::now() + LONGEST_LOOK);
}

std::string otherSceneWords(const std::string& scene) {
    const std::string name = scene.empty() ? "a new one" : "'" + Roots::toProjectRelative(scene) + "'";
    return "The open scene is " + name + " now, and no longer the one of your last call. A number means another entity there, so look with 'find' before you change anything.\n";
}

} // namespace

AgentDoor::~AgentDoor() {
    close();
}

void AgentDoor::update(EditorCoreContext& ec, BuildController& build) {
    const bool played = ec.frame.chrome.hands != nullptr;
    if (!ec.opening) follow(ec.state);
    if (m_listener)  welcome();
    if (!ec.opening) serveAll(ec, build);
    // An agent that has gone in the middle of a game leaves it standing still.
    if (played && !ec.frame.chrome.hands) GameTools::pause(ec);
}

void AgentDoor::follow(const EditorState& state) {
    const bool wanted = state.person.prefs.letAgentsIn && state.project.open;
    const std::filesystem::path project = wanted ? Roots::projectRoot() : std::filesystem::path();
    if (project == m_project) return;
    close();
    if (wanted) open(project);
}

void AgentDoor::serveAll(EditorCoreContext& ec, BuildController& build) {
    for (Guest& guest : m_guests) serve(ec, build, guest);
    const auto gone = std::remove_if(m_guests.begin(), m_guests.end(), [](const Guest& guest) { return !guest.connection->isOpen(); });
    m_guests.erase(gone, m_guests.end());
}

uint16_t AgentDoor::port() const { return m_listener ? m_listener->port() : 0; }

std::vector<std::string> AgentDoor::names() const {
    std::vector<std::string> names;
    for (const Guest& guest : m_guests) {
        if (!guest.name.empty()) names.push_back(guest.name);
    }
    return names;
}

void AgentDoor::open(const std::filesystem::path& project) {
    m_project = project;
    const std::filesystem::path folder = EditorSettings::agentDoors();
    if (folder.empty()) LOG_ERROR("No AI agent can connect: there is no folder for the editor's settings");
    if (folder.empty() || !makePrivate(folder)) return;

    DoorFile door{project.generic_string(), 0, newWord(), newWord()};
    m_listener.emplace(door.word, LONGEST_LINE);
    door.port = m_listener->port();
    // Named after the port, so the file that a crash left goes once another editor gets its port.
    m_file = fileOf(door.port);
    json written = ReflectJson::toJson(door);
    if (!m_listener->isListening() || !writeJsonFile(m_file, written, DOOR)) {
        m_listener.reset();
        m_file.clear();
        return;
    }
    m_greeting = door.greeting;
    LOG_INFO("AI agents are let into this project");
}

void AgentDoor::close() {
    if (m_listener) LOG_INFO("AI agents are no longer let in");
    m_guests.clear();
    m_listener.reset();
    std::error_code ec;
    if (!m_file.empty()) Platform::removeFile(m_file, ec);
    if (ec) LOG_WARNING("'%s' could not be deleted: %s", m_file.string().c_str(), ec.message().c_str());
    m_file.clear();
    m_project.clear();
}

void AgentDoor::welcome() {
    while (auto connection = m_listener->accept()) {
        connection->send(m_greeting);
        m_guests.push_back({std::move(connection), {}, std::make_unique<LogTail>(), {}, {}, {}});
        m_guests.back().log->open(Log::filePath(), Log::runStart());
    }
}

void AgentDoor::serve(EditorCoreContext& ec, BuildController& build, Guest& guest) {
    AgentCall call{ec, *guest.log, build, guest.end};
    const std::string& scene = ec.state.document.path;
    const auto send = [&guest, &scene](AgentAnswer answer) {
        guest.work = std::move(answer.later);
        if (guest.work) return;
        guest.scene = scene;
        guest.connection->send(JsonRpc::lineOf({{TEXT, answer.text}, {REFUSED, answer.refused}, {PICTURE, answer.picture}}));
    };
    if (guest.work) {
        // A caller says nothing before it has its answer. This finds out that it is gone, and drops its work with it.
        if (guest.connection->receive()) guest.connection->close();
        if (!guest.connection->isOpen()) return;
        send(guest.work(call));
    }
    while (!guest.work) {
        const auto line = guest.connection->receive();
        if (!line) return;
        try {
            const json asked = parseJson(*line);
            if (asked.contains(EVENT)) {
                send(m_hear(asked[EVENT]));
                continue;
            }
            const std::string name = asked.at(AGENT);
            if (guest.name.empty()) LOG_INFO("%s works in this project now", name.c_str());
            guest.name = name;
            const std::string tool = asked.at(TOOL);
            guest.end = std::chrono::steady_clock::now() + LONGEST_CALL;
            call.end  = guest.end;
            const AgentWork work   = [tool, given = asked.at(GIVEN)](AgentCall& now) { return runAgentTool(now, tool, given); };
            const AgentTool* known = agentToolNamed(tool);
            const std::string news = guest.scene && *guest.scene != scene ? otherSceneWords(scene) : "";
            if (!news.empty() && known && !known->reads) {
                send({news, true});
                continue;
            }
            // While the game plays, the editor reads no file again (EditorCook::update).
            const bool looks = known && known->files && !ec.play.isPlaying();
            send(withWords(looks ? afterLook(call, work) : work(call), news));
        } catch (const json::exception& error) {
            LOG_ERROR("Hanging up on what is no AgentCaller: %s", error.what());
            guest.connection->close();
        }
    }
}

AgentAnswer AgentCaller::call(const std::string& agent, const std::string& tool, const json& given) {
    return exchange({{AGENT, agent}, {TOOL, tool}, {GIVEN, given}});
}

AgentAnswer AgentCaller::tell(const json& event) { return exchange({{EVENT, event}}); }

AgentAnswer AgentCaller::exchange(const json& asked) {
    if (!connect()) return {NO_EDITOR, true};
    m_editor->send(JsonRpc::lineOf(asked));
    for (;;) {
        if (const auto line = m_editor->receive()) {
            try {
                const json answer = parseJson(*line);
                return {answer.at(TEXT), answer.at(REFUSED), nullptr, answer.at(PICTURE)};
            } catch (const json::exception&) {
                m_editor.reset();
                return {EDITOR_ODD, true};
            }
        }
        if (!m_editor->isOpen()) return {EDITOR_GONE, true};
        std::this_thread::sleep_for(LOOK_EVERY);
    }
}

bool AgentCaller::connect() {
    // Nothing comes between two calls. This only finds out whether the editor is still there.
    if (m_editor) m_editor->receive();
    if (m_editor && m_editor->isOpen()) return true;
    for (const std::filesystem::path& file : m_port ? std::vector<std::filesystem::path>{fileOf(m_port)} : doorFiles()) {
        m_editor = knock(file, m_project);
        if (m_editor) return true;
    }
    return false;
}

} // namespace Vkm::Engine
