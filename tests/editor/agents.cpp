// What an AI agent is told, and who gets in.

#define VKM_LOG_CATEGORY "GAME"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/log_file.h"

#include "agent/agent_door.h"
#include "agent/agent_tools.h"
#include "agent/mcp_server.h"
#include "ecs/component/light/light.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "editor_settings.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "log_tail.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

constexpr const char* NEWEST = "2026-07-28";

constexpr auto NO_END = std::chrono::steady_clock::time_point::max();  ///< Of a call that may take as long as it wants.

json reply(McpServer& server, const std::string& method, const json& params = json::object()) {
    const json asked = {{"jsonrpc", "2.0"}, {"id", 7}, {"method", method}, {"params", params}};
    const std::optional<std::string> answer = server.answer(asked.dump());
    REQUIRE(answer);
    CHECK(answer->find('\n') == std::string::npos);
    json said = json::parse(*answer);
    CHECK(said["id"] == 7);
    return said;
}

struct Guest {
    explicit Guest(EditorCoreContext& context) : ec(context) { log.open(Vkm::Log::filePath(), Vkm::Log::runStart()); }

    EditorCoreContext& ec;
    LogTail            log;

    AgentAnswer call(const std::string& tool, const json& given) {
        AgentCall call{ec, log};
        return runAgentTool(call, tool, given);
    }

    // What becomes of an answer in the frame after.
    AgentAnswer next(const AgentAnswer& answer) {
        AgentCall call{ec, log, build, NO_END};
        return answer.later(call);
    }

    // A tool that changes something answers a frame after it was called.
    AgentAnswer answered(const std::string& tool, const json& given) {
        AgentAnswer answer = call(tool, given);
        if (answer.later) answer = next(answer);
        CHECK(!answer.later);
        return answer;
    }

    std::string told(const std::string& tool, const json& given = json::object()) {
        const AgentAnswer answer = answered(tool, given);
        CHECK(!answer.refused);
        return answer.text;
    }

    std::string refused(const std::string& tool, const json& given) {
        const AgentAnswer answer = answered(tool, given);
        CHECK(answer.refused);
        return answer.text;
    }
};

bool has(const std::string& text, const std::string& words) {
    return text.find(words) != std::string::npos;
}

EntityId placed(Scene& scene, const char* name, const glm::vec3& at) {
    const EntityId id = scene.createEntity();
    scene.add(id, makeName(name));
    Transform transform;
    transform.position = at;
    scene.add(id, transform);
    return id;
}

} // namespace

TEST("an agent of any version of the protocol learns the tools, and has them called") {
    std::string asked;
    McpServer server([&asked](const std::string& agent, const std::string& tool, const json& given) {
        asked = agent + ", " + tool + ", " + given.dump();
        return AgentAnswer{"two lamps"};
    });

    const json shaken = reply(server, "initialize", {{"protocolVersion", "2025-06-18"}, {"clientInfo", {{"name", "helper"}}}})["result"];
    CHECK(shaken["protocolVersion"] == "2025-06-18");
    CHECK(shaken["serverInfo"]["name"] == VKM_ENGINE_NAME);
    CHECK(reply(server, "initialize", {{"protocolVersion", "1999-01-01"}})["result"]["protocolVersion"] == "2025-11-25");
    CHECK(!server.answer(R"({"jsonrpc": "2.0", "method": "notifications/initialized"})"));

    const json tools = reply(server, "tools/list")["result"]["tools"];
    // What the list costs an agent from its first word on.
    CHECK(tools.dump().size() <= 16 * 1024);
    json find;
    std::vector<std::string> readers;
    for (const json& tool : tools) {
        if (tool["name"] == "find") find = tool["inputSchema"];
        if (tool["annotations"]["readOnlyHint"] == true) readers.push_back(tool["name"]);
        CHECK(tool["annotations"]["openWorldHint"] == false);
        for (const auto& [name, taken] : tool["inputSchema"]["properties"].items()) CHECK(taken["description"].is_string());
    }
    CHECK(find["properties"]["place"]["minItems"] == 3);
    CHECK(find["required"].empty());
    // An agent may ask its person before it calls any other.
    CHECK(readers == std::vector<std::string>{"project", "manual", "find", "read", "look", "assets", "log"});

    const json result = reply(server, "tools/call", {{"name", "find"}, {"arguments", {{"name", "lamp"}}}})["result"];
    CHECK(result["content"] == json::array({{{"type", "text"}, {"text", "two lamps"}}}));
    CHECK(result["isError"] == false);
    CHECK(asked == R"(helper, find, {"name":"lamp"})");

    json meta = {{"io.modelcontextprotocol/protocolVersion", NEWEST}, {"io.modelcontextprotocol/clientInfo", {{"name", "helper"}, {"title", "The Helper"}}}};
    const json found = reply(server, "server/discover", {{"_meta", meta}})["result"];
    CHECK(found["supportedVersions"] == json::array({NEWEST}));
    CHECK(found["resultType"] == "complete");
    CHECK(reply(server, "tools/call", {{"_meta", meta}, {"name", "project"}})["result"]["resultType"] == "complete");
    CHECK(asked == "The Helper, project, {}");
    meta["io.modelcontextprotocol/protocolVersion"] = "2031-01-01";
    CHECK(reply(server, "tools/list", {{"_meta", meta}})["error"]["data"]["supported"] == json::array({NEWEST}));

    CHECK(reply(server, "tools/call", {{"name", "fly"}})["error"]["code"] == -32602);
    CHECK(reply(server, "resources/list")["error"]["code"] == -32601);
    CHECK(json::parse(*server.answer("{"))["error"]["code"] == -32700);
    CHECK(json::parse(*server.answer("[]"))["error"]["code"] == -32600);
}

TEST("what an agent gets wrong is refused in words that say what to do instead") {
    openProject();
    Bench bench;
    Guest agent(bench.desk.ec);

    CHECK(has(agent.refused("find", {{"nmae", "lamp"}}), "this tool takes: name, component, place, within, under"));
    CHECK(has(agent.refused("find", {{"place", {1, 2}}, {"within", 3}}), "'place' cannot be [1,2]"));
    CHECK(has(agent.refused("find", {{"place", {1, 2, 3}}}), "'within'"));
    CHECK(has(agent.refused("find", {{"component", "Lihgt"}}), "Light, Camera"));
    CHECK(has(agent.refused("read", json::object()), "'entities' is missing"));
    CHECK(has(agent.refused("read", {{"entities", {4000}}}), "no entity has the number 4000"));
    CHECK(has(agent.refused("assets", {{"kind", "sound"}}), "'sound'"));
    CHECK(has(agent.refused("manual", {{"page", "../../secret"}}), "Its pages are: "));
    CHECK(has(agent.refused("manual", {{"page", "physics"}, {"section", "Magnets"}}), "Its sections are:"));
}

TEST("an agent finds entities by name, component, place and parent, and reads their values") {
    openProject();
    Bench bench;
    Scene& scene = bench.desk.scene();
    const EntityId pier = placed(scene, "Pier", {10.0f, 0.0f, 0.0f});
    const EntityId lamp = placed(scene, "Lamp", {0.0f, 3.0f, 0.0f});
    const EntityId boat = placed(scene, "Boat", {-20.0f, 0.0f, 0.0f});
    scene.add(lamp, Light{}).intensity = 40.0f;
    HierarchyOperations::setParent(scene, lamp, pier);
    Guest agent(bench.desk.ec);

    const std::string line = std::to_string(lamp.slot()) + " Lamp (Light) at 10.00 3.00 0.00, in " + std::to_string(pier.slot()) + "\n";
    const auto isLamp = [&](const json& asked) { return agent.told("find", asked) == "1 of 3 entities:\n" + line; };
    CHECK(isLamp({{"name", "lam"}}));
    CHECK(isLamp({{"component", "Light"}}));
    CHECK(isLamp({{"place", {10, 3, 0}}, {"within", 1}}));
    CHECK(isLamp({{"under", pier.slot()}}));
    CHECK(has(agent.told("find"), std::to_string(boat.slot()) + " Boat at -20.00 0.00 0.00\n"));

    for (int i = 0; i < 2000; ++i) placed(scene, "Bollard", glm::vec3(0.0f));
    const std::string many = agent.told("find", {{"name", "Bollard"}});
    CHECK(has(many, "2000 of 2003 entities:\n"));
    CHECK(has(many, " more are left out: ask for fewer at once)\n"));
    CHECK(many.size() <= LONGEST_ANSWER);

    const json read = json::parse(agent.told("read", {{"entities", {lamp.slot()}}, {"components", {"Light", "Hierarchy"}}}));
    CHECK(read["id"] == lamp.slot());
    CHECK(read["components"]["Light"]["intensity"] == 40.0);
    CHECK(!read["components"].contains("Transform"));
}

TEST("an agent reads the manual by page, by section and by a search") {
    openProject();
    Bench bench;
    Guest agent(bench.desk.ec);

    CHECK(has(agent.told("manual"), "# "));
    CHECK(agent.told("manual", {{"page", "../docs/physics.md"}}) == agent.told("manual", {{"page", "physics"}}));
    const std::string light = agent.told("manual", {{"page", "reference/components"}, {"section", "light"}});
    CHECK(has(light, "`intensity`"));
    const std::string whole = agent.told("manual", {{"page", "reference/components"}});
    CHECK(has(whole, "- Rigidbody\n"));
    CHECK(!has(whole, "`intensity`"));
    CHECK(has(agent.told("manual", {{"search", "RIGIDBODY mass"}}), "page 'reference/components', section 'Rigidbody'"));

    McpServer withoutEditor([](const std::string&, const std::string&, const json&) { return AgentAnswer{"nobody is there", true}; });
    const json first = reply(withoutEditor, "tools/call", {{"name", "manual"}})["result"];
    CHECK(first["content"][0]["text"] == agent.told("manual"));
}

TEST("an agent learns where the project stands, what it has to place, and what was logged since it last asked") {
    const fs::path project = openProject();
    std::ofstream(project / "scenes" / "harbor.json") << "{}";
    std::ofstream(project / "prefabs" / "lamp.json") << "{}";
    Bench bench;
    Guest agent(bench.desk.ec);

    const std::string stands = agent.told("project");
    CHECK(has(stands, project.generic_string()));
    CHECK(has(stands, "Scenes: scenes/harbor.json\n"));
    CHECK(has(stands, "Game: stopped\n"));
    CHECK(has(stands, "Selected by the person: nothing\n"));
    Selection& selection = bench.desk.state.document.selection;
    selection.select(placed(bench.desk.scene(), "Lamp 2", glm::vec3(0.0f)));
    CHECK(has(agent.told("project"), "Selected by the person: 1 Lamp 2\n"));
    for (int i = 0; i < 20; ++i) selection.add(placed(bench.desk.scene(), "Bench", glm::vec3(0.0f)));
    const std::string many = agent.told("project");
    CHECK(has(many, "Selected by the person: 1 Lamp 2, 2 Bench, 3 Bench, "));
    CHECK(has(many, ", 20 Bench and 1 more\n"));
    selection.selectWorld();
    CHECK(has(agent.told("project"), "Selected by the person: the World"));
    bench.desk.startPlay();
    CHECK(has(agent.told("project"), "Game: playing, and paused\n"));
    bench.desk.stop();

    CHECK(agent.told("assets") == "prefab, 1:\n  prefabs/lamp.json\n");
    CHECK(agent.told("assets", {{"kind", "mesh"}}) == "The project has none.\n");

    const auto logged = [&](const json& asked) {
        Vkm::Log::flush();
        return agent.told("log", asked);
    };
    logged(json::object());
    CHECK(logged(json::object()) == "Nothing new.\n");
    LOG_WARNING("the tide turns");
    for (int i = 0; i < 2; ++i) LOG_ERROR("a boat is adrift");
    const std::string heard = logged({{"level", "Error"}});
    CHECK(has(heard, "Error GAME: a boat is adrift (2 times)\n"));
    CHECK(!has(heard, "tide"));
    CHECK(has(heard, "(1 less important lines are left out)"));
    for (int i = 0; i < 3000; ++i) LOG_WARNING("wave %d", i);
    const std::string waves = logged(json::object());
    CHECK(waves.size() < 34 * 1024);
    CHECK(has(waves, "older lines are left out"));
    CHECK(has(waves, ": wave 2999\n"));
}

TEST("an agent gets in only while the person lets agents in, and waits while a world opens") {
    const fs::path project = openProject();
    Bench bench;
    EditorCoreContext& ec = bench.desk.ec;
    ec.state.project.open = true;
    AgentDoor door;
    AgentCaller caller(project);
    const json nothing = json::object();
    const auto call    = [&] { return std::async(std::launch::async, [&] { return caller.call("helper", "project", nothing); }); };
    const auto served = [&](std::future<AgentAnswer> answer) {
        while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) door.update(ec);
        return answer.get();
    };
    door.update(ec);
    CHECK(has(served(call()).text, "Preferences > AI Agents"));

    ec.state.person.prefs.letAgentsIn = true;
    door.update(ec);
#if !defined(_WIN32)
    CHECK(fs::status(EditorSettings::agentDoors()).permissions() == fs::perms::owner_all);
#endif
    CHECK(has(served(call()).text, project.generic_string()));
    CHECK(door.names() == std::vector<std::string>{"helper"});
    CHECK(has(AgentCaller(project.parent_path()).call("another", "project", nothing).text, "No editor has this project open"));

    // The preference counts once the world is there.
    ec.opening                        = true;
    ec.state.person.prefs.letAgentsIn = false;
    std::future<AgentAnswer> waits = call();
    door.update(ec);
    CHECK(waits.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout);
    CHECK(door.names().size() == 1);
    ec.opening = false;
    const AgentAnswer sentAway = served(std::move(waits));
    CHECK(sentAway.refused);
    CHECK(has(sentAway.text, "sent you away"));
    CHECK(door.names().empty());
    CHECK(fs::is_empty(EditorSettings::agentDoors()));
}

TEST("an agent finds the editor that was opened last, past the file that a crash left") {
    const fs::path project = openProject();
    Bench bench;
    EditorCoreContext& ec = bench.desk.ec;
    ec.state.project.open             = true;
    ec.state.person.prefs.letAgentsIn = true;
    AgentDoor door;
    door.update(ec);
    const fs::path stale = EditorSettings::agentDoors() / "1.json";
    json left = {{"project", project.generic_string()}, {"port", 1}, {"word", "gone"}};
    REQUIRE(writeJsonFile(stale, left, "A door"));
    fs::last_write_time(stale, fs::last_write_time(stale) + std::chrono::seconds(1));

    std::future<AgentAnswer> answer = std::async(std::launch::async, [&] { return AgentCaller(project).call("helper", "project", json::object()); });
    while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) door.update(ec);
    CHECK(!answer.get().refused);
    CHECK(!fs::exists(stale));
}
