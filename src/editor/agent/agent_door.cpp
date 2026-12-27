#define VKM_LOG_CATEGORY "AGENT"

#include "agent/agent_door.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/log_file.h"
#include "vkm_log/logger.h"

#include "base/reflect/reflect.h"
#include "editor_core_context.h"
#include "editor_settings.h"
#include "editor_state.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/list_files.h"
#include "io/project/roots.h"

namespace Vkm::Engine {

struct DoorFile {
    std::string project;
    uint16_t    port = 0;
    std::string word;
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::DoorFile)
    VKM_F(project)
    VKM_F(port)
    VKM_F(word)
VKM_REFLECT_END()

namespace Vkm::Engine {

namespace {

using nlohmann::json;

constexpr size_t LONGEST_LINE = 1024 * 1024;  ///< In bytes, of a call or an answer. Far more than either has.

constexpr std::chrono::milliseconds LOOK_EVERY{1};  ///< How often a caller looks whether the answer has come.

constexpr const char* DOOR = "The door for AI agents";

// The keys of a call and of its answer.
constexpr const char* AGENT   = "agent";
constexpr const char* TOOL    = "tool";
constexpr const char* GIVEN   = "given";
constexpr const char* TEXT    = "text";
constexpr const char* REFUSED = "refused";

constexpr const char* NO_EDITOR =
    "No editor has this project open and lets agents in. Ask the person to open the project, with 'vkm edit', "
    "and to turn on Preferences > AI Agents > Let Agents In. Then try again. 'manual' answers without it.";
constexpr const char* EDITOR_GONE = "The editor was closed, or the person sent you away. Ask them before you go on.";

// A text may come from a file, and a file may hold anything.
std::string lineOf(const json& said) {
    return said.dump(-1, ' ', false, json::error_handler_t::replace);
}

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

std::unique_ptr<Platform::LocalConnection> knock(const std::filesystem::path& file, const std::filesystem::path& project) {
    json read;
    DoorFile door;
    if (!readJsonFile(file, read, DOOR)) return nullptr;
    ReflectJson::fromJson(read, door, file.string());
    std::error_code ec;
    if (!std::filesystem::equivalent(door.project, project, ec)) return nullptr;
    auto connection = Platform::LocalConnection::connect(door.port, door.word, LONGEST_LINE);
    // An editor that crashed left it.
    if (!connection) std::filesystem::remove(file, ec);
    return connection;
}

} // namespace

AgentDoor::~AgentDoor() {
    close();
}

void AgentDoor::update(EditorCoreContext& ec) {
    if (ec.opening) return;
    const EditorState& state = ec.state;
    const bool wanted = state.person.prefs.letAgentsIn && state.project.open;
    const std::filesystem::path project = wanted ? Roots::projectRoot() : std::filesystem::path();
    if (project != m_project) {
        close();
        if (wanted) open(project);
    }
    if (!m_listener) return;

    welcome();
    for (Guest& guest : m_guests) serve(ec, guest);
    const auto gone = std::remove_if(m_guests.begin(), m_guests.end(), [](const Guest& guest) { return !guest.connection->isOpen(); });
    m_guests.erase(gone, m_guests.end());
}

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
    if (folder.empty() || !makePrivate(folder)) return;

    DoorFile door{project.generic_string(), 0, newWord()};
    m_listener.emplace(door.word, LONGEST_LINE);
    door.port = m_listener->port();
    // Named after the port, so the file that a crash left goes once another editor gets its port.
    m_file = folder / (std::to_string(door.port) + ".json");
    json written = ReflectJson::toJson(door);
    if (!m_listener->isListening() || !writeJsonFile(m_file, written, DOOR)) {
        m_listener.reset();
        m_file.clear();
        return;
    }
    LOG_INFO("AI agents are let into this project");
}

void AgentDoor::close() {
    if (m_listener) LOG_INFO("AI agents are no longer let in");
    m_guests.clear();
    m_listener.reset();
    std::error_code ec;
    if (!m_file.empty()) std::filesystem::remove(m_file, ec);
    if (ec) LOG_WARNING("'%s' could not be deleted: %s", m_file.string().c_str(), ec.message().c_str());
    m_file.clear();
    m_project.clear();
}

void AgentDoor::welcome() {
    while (auto connection = m_listener->accept()) {
        m_guests.push_back({std::move(connection), {}, std::make_unique<LogTail>(), {}});
        m_guests.back().log->open(Log::filePath(), Log::runStart());
    }
}

void AgentDoor::serve(EditorCoreContext& ec, Guest& guest) {
    AgentCall call{ec, *guest.log};
    const auto send = [&guest](AgentAnswer answer) {
        guest.work = std::move(answer.later);
        if (!guest.work) guest.connection->send(lineOf({{TEXT, answer.text}, {REFUSED, answer.refused}}));
    };
    if (guest.work) send(guest.work(call));
    while (!guest.work) {
        const auto line = guest.connection->receive();
        if (!line) return;
        try {
            const json asked = parseJson(*line);
            const std::string name = asked.at(AGENT);
            if (guest.name.empty()) LOG_INFO("%s works in this project now", name.c_str());
            guest.name = name;
            send(runAgentTool(call, asked.at(TOOL), asked.at(GIVEN)));
        } catch (const json::exception& error) {
            LOG_ERROR("Hanging up on what is no AgentCaller: %s", error.what());
            guest.connection->close();
        }
    }
}

AgentAnswer AgentCaller::call(const std::string& agent, const std::string& tool, const json& given) {
    if (!connect()) return {NO_EDITOR, true};
    m_editor->send(lineOf({{AGENT, agent}, {TOOL, tool}, {GIVEN, given}}));
    for (;;) {
        if (const auto line = m_editor->receive()) {
            const json answer = parseJson(*line);
            return {answer.at(TEXT), answer.at(REFUSED)};
        }
        if (!m_editor->isOpen()) return {EDITOR_GONE, true};
        std::this_thread::sleep_for(LOOK_EVERY);
    }
}

bool AgentCaller::connect() {
    // Nothing comes between two calls. This only finds out whether the editor is still there.
    if (m_editor) m_editor->receive();
    if (m_editor && m_editor->isOpen()) return true;
    for (const std::filesystem::path& file : doorFiles()) {
        m_editor = knock(file, m_project);
        if (m_editor) return true;
    }
    return false;
}

} // namespace Vkm::Engine
