#include "agent/mcp_server.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_platform/process/this_process.h"

#include "agent/json_rpc.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"

namespace Vkm::Engine {

namespace {

using nlohmann::json;
using namespace JsonRpc;

// The versions that begin with a handshake, the newest first. An agent that asks for another one gets the newest.
constexpr const char* SHAKEN_VERSIONS[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};

// The version without a handshake. Each of its requests names it.
constexpr const char* PLAIN_VERSION = "2026-07-28";
constexpr const char* VERSION_KEY   = "io.modelcontextprotocol/protocolVersion";
constexpr const char* CLIENT_KEY    = "io.modelcontextprotocol/clientInfo";
constexpr const char* SERVER_KEY    = "io.modelcontextprotocol/serverInfo";

constexpr const char* INSTRUCTIONS =
    "These tools work in the game project that a person has open in the editor of vkmEngine, a game engine in C++. "
    "The person sees what you do, and works in the same scene.\n"
    "Begin with 'project', then read the page of 'manual' for what you are about to do: the engine is not one you know.\n"
    "You write the game's code, in the project's src/, with your own tools, and so any other file. "
    "Change the open scene with 'edit' and save it with 'scene', and never write its file yourself: the editor has it open.\n"
    "An entity goes by its number, the same as in the scene's file. "
    "Lengths are in meters, x is right, y is up, and forward is -z.";

constexpr int UNKNOWN_VERSION = -32022;  ///< An error of this protocol alone.

struct ProtocolError {
    int         code = 0;
    std::string what;
    json        data = nullptr;  ///< Null for none.
};

std::string refusalLine(const json& id, const ProtocolError& error) {
    json said = {{"code", error.code}, {"message", error.what}};
    if (!error.data.is_null()) said["data"] = error.data;
    return errorLine(id, std::move(said));
}

json serverInfo() {
    return {{"name", VKM_ENGINE_NAME}, {"version", VKM_ENGINE_VERSION}};
}

json handshake(const std::string& asked) {
    const auto known = std::find(std::begin(SHAKEN_VERSIONS), std::end(SHAKEN_VERSIONS), asked);
    return {
        {"protocolVersion", known != std::end(SHAKEN_VERSIONS) ? *known : SHAKEN_VERSIONS[0]},
        {"capabilities", {{"tools", json::object()}}},
        {"serverInfo", serverInfo()},
        {"instructions", INSTRUCTIONS},
    };
}

// Another build of the engine may have other tools, so an agent looks again.
json forNow(json result) {
    result["ttlMs"]      = 0;
    result["cacheScope"] = "private";
    return result;
}

json discovery() {
    return forNow({
        {"supportedVersions", json::array({PLAIN_VERSION})},
        {"capabilities", {{"tools", json::object()}}},
        {"_meta", {{SERVER_KEY, serverInfo()}}},
        {"instructions", INSTRUCTIONS},
    });
}

json toolList() {
    json tools = json::array();
    for (const AgentTool& tool : agentTools()) {
        const json hints = {{"readOnlyHint", tool.reads}, {"openWorldHint", false}};
        tools.push_back({{"name", tool.name}, {"description", tool.what}, {"inputSchema", tool.schema()}, {"annotations", hints}});
    }
    return forNow({{"tools", std::move(tools)}});
}

} // namespace

ToolServer toolServer() { return {Roots::vkmTool().string(), {"mcp", Roots::projectRoot().string()}}; }

ToolServer toolServer(uint16_t door) { return {(Platform::executableDir() / VKM_EDITOR_PROGRAM).string(), {McpServer::FLAG, std::to_string(door)}}; }

nlohmann::ordered_json toolServerConfig(const ToolServer& server) {
    return {{"mcpServers", {{McpServer::NAME, {{"command", server.command}, {"args", server.args}}}}}};
}

std::optional<std::string> McpServer::answer(const std::string& line) {
    json message;
    try {
        message = parseJson(line);
    } catch (const json::exception&) {
        return refusalLine(nullptr, {NOT_JSON, "this is not JSON"});
    }
    const std::string method = textIn(message, "method");
    if (method.empty()) return refusalLine(nullptr, {NO_REQUEST, "a message is an object with a 'method'"});
    const auto id = message.find("id");
    if (id == message.end()) return std::nullopt;

    const json& params = objectIn(message, "params");
    const json& meta   = objectIn(params, "_meta");
    const std::string version = textIn(meta, VERSION_KEY);
    meet(objectIn(meta, CLIENT_KEY));
    try {
        if (!version.empty() && version != PLAIN_VERSION) {
            const json known = {{"supported", json::array({PLAIN_VERSION})}, {"requested", version}};
            throw ProtocolError{UNKNOWN_VERSION, "this version of the protocol is not known here", known};
        }
        json result = resultOf(method, params);
        if (!version.empty()) result["resultType"] = "complete";
        return resultLine(*id, std::move(result));
    } catch (const ProtocolError& error) {
        return refusalLine(*id, error);
    }
}

json McpServer::resultOf(const std::string& method, const json& params) {
    if (method == "tools/call")      return callTool(params);
    if (method == "tools/list")      return toolList();
    if (method == "server/discover") return discovery();
    if (method == "ping")            return json::object();
    if (method == "initialize") {
        meet(objectIn(params, "clientInfo"));
        return handshake(textIn(params, "protocolVersion"));
    }
    throw ProtocolError{NO_METHOD, "there is no method '" + method + "'"};
}

json McpServer::callTool(const json& params) {
    const std::string name = textIn(params, "name");
    const AgentTool* tool  = agentToolNamed(name);
    if (!tool) throw ProtocolError{WRONG_PARAMS, "Unknown tool: " + name};
    const json given = params.value("arguments", json::object());
    if (!given.is_object()) throw ProtocolError{WRONG_PARAMS, "'arguments' is not an object"};

    const AgentAnswer answer = tool->alone ? runAlone(*tool, given) : m_callTool(m_agent, name, given);
    json content = json::array({{{"type", "text"}, {"text", answer.text}}});
    if (!answer.picture.empty()) content.push_back({{"type", "image"}, {"data", answer.picture}, {"mimeType", "image/jpeg"}});
    return {{"content", std::move(content)}, {"isError", answer.refused}};
}

void McpServer::meet(const json& client) {
    const std::string title = textIn(client, "title");
    const std::string name  = title.empty() ? textIn(client, "name") : title;
    if (!name.empty()) m_agent = name;
}

} // namespace Vkm::Engine
