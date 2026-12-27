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

#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "actions/prefab_actions.h"
#include "actions/transform_drag.h"
#include "agent/agent_door.h"
#include "agent/agent_tools.h"
#include "agent/mcp_server.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/component/light/light.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "editor_settings.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/project/project.h"
#include "log_tail.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"
#include "toasts.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/projects.h"

namespace EditorAgents {

enum class Mood { Calm, Wild, Count };

class Flicker : public Vkm::Engine::Behavior<Flicker> {
    public:
        float                 speed = 1.0f;
        Mood                  mood  = Mood::Calm;
        Vkm::Engine::EntityId after;
};

} // namespace EditorAgents

VKM_ENUM_NAMES(::EditorAgents::Mood, "Calm", "Wild")
VKM_BEHAVIOR(::EditorAgents::Flicker)
    VKM_F(speed, "Blinks a second")
    VKM_F(mood, "How it blinks")
    VKM_F(after, "The lamp that it blinks after")
VKM_REFLECT_END()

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

    CHECK(has(agent.refused("find", {{"nmae", "lamp"}}), "this tool takes no 'nmae'. It takes: component, name, place, under, within"));
    CHECK(has(agent.refused("find", {{"place", {1, 2}}, {"within", 3}}), "'place' cannot be [1,2]. It takes a list of 3, each a number"));
    CHECK(has(agent.refused("find", {{"place", {1, 2, 3}}}), "'within'"));
    CHECK(has(agent.refused("find", {{"component", "Lihgt"}}), "Light, Camera"));
    CHECK(has(agent.refused("read", json::object()), "'entities' is missing"));
    CHECK(has(agent.refused("read", {{"entities", {4000}}}), "no entity has the number 4000"));
    CHECK(has(agent.refused("assets", {{"kind", "sound"}}), "audioClip, terrain"));
    CHECK(has(agent.refused("manual", {{"page", "../../secret"}}), "Its pages are: "));
    CHECK(has(agent.refused("manual", {{"page", "physics"}, {"section", "Magnets"}}), "Its sections are:"));
}

TEST("an agent finds entities by name, component, place and parent, and reads their values") {
    openProject();
    Bench bench;
    Scene& scene = bench.desk.scene();
    const EntityId pier = placed(scene, "Pier", {10.0f, 0.0f, 0.0f});
    const EntityId lamp = placed(scene, "Lamp", {0.0f, 3.0f, 0.0f});
    placed(scene, "Boat", {-20.0f, 0.0f, 0.0f});
    scene.add(lamp, Light{}).intensity = 40.0f;
    HierarchyOperations::setParent(scene, lamp, pier);
    Guest agent(bench.desk.ec);

    const std::string line = std::to_string(lamp.slot()) + " Lamp (Light) at 10.00 3.00 0.00, in " + std::to_string(pier.slot()) + "\n";
    const auto isLamp = [&](const json& asked) { return agent.told("find", asked) == "1 of 3 entities:\n" + line; };
    CHECK(isLamp({{"name", "lam"}}));
    CHECK(isLamp({{"component", "Light"}}));
    CHECK(isLamp({{"place", {10, 3, 0}}, {"within", 1}}));
    CHECK(isLamp({{"under", pier.slot()}, {"name", "a"}}));
    const std::string around = agent.told("find", {{"place", {-20, 0, 0}}, {"within", 100}});
    CHECK(around.find("Boat") < around.find("Pier"));
    CHECK(agent.told("find") == "2 of 3 entities at the top of the scene:\n1 Pier at 10.00 0.00 0.00, 1 below it\n3 Boat at -20.00 0.00 0.00\n");
    CHECK(agent.told("find", {{"under", pier.slot()}}) == "1 of 3 entities right below it:\n" + line);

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

TEST("what an agent changes in one call is one step of undo, and the person's selection stays") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Scene& scene = desk.scene();
    const EntityId pier = placed(scene, "Pier", {10.0f, 0.0f, 0.0f});
    const EntityId boat = placed(scene, "Boat", {-20.0f, 0.0f, 0.0f});
    REQUIRE((pier.slot() == 1 && boat.slot() == 2));
    scene.add(boat, Light{});
    desk.state.document.selection.select(boat);
    const CommandStack& history = desk.state.document.commands;
    const std::string before    = desk.sceneText();
    Guest agent(desk.ec);

    const std::string said = agent.told("edit", R"({"title": "A lit pier", "changes": [
        {"make": "Point Light", "parent": 1, "set": {
            "Name": {"value": "Lamp"}, "Transform": {"position": [0, 3, 0]}, "Light": {"intensity": 40}, "Flicker": {"mood": "Wild"}}},
        {"copy": 2, "as": "row", "parent": 1, "set": {"Transform": {"scale": [2, 2, 2]}}, "remove": ["Light"]},
        {"make": "Empty", "parent": "row"},
        {"entity": 2, "destroy": true}
    ]})"_json);
    CHECK(said == "3 Lamp (Light, Flicker) at 10.00 3.00 0.00, in 1\n4 Boat at -20.00 0.00 0.00, in 1\n5 Empty at -20.00 0.00 0.00, in 4\n2 Boat is deleted, with 0 below it\n");
    const json lamp = json::parse(agent.told("read", R"({"entities": [3]})"_json))["components"];
    CHECK(lamp["Light"]["intensity"] == 40.0);
    CHECK(lamp["Script"]["behaviors"][0]["properties"] == R"({"after": 0, "mood": "Wild", "speed": 1.0})"_json);
    CHECK(json::parse(agent.told("read", R"({"entities": [3], "components": ["Flicker"]})"_json))["components"] == R"({"Flicker": {"after": 0, "mood": "Wild", "speed": 1.0}})"_json);
    CHECK(history.undoDepth() == 1);
    CHECK(std::string(history.undoLabel()) == "A lit pier");
    CHECK(desk.state.document.selection.entities().empty());

    agent.told("edit", R"({"title": "Brighter", "changes": [
        {"entity": 3, "set": {"Light": {"intensity": 80}, "Flicker": {"speed": 4}, "Name": {"value": "Lantern"}}},
        {"entity": 3, "parent": 0},
        {"copy": 4, "as": "skiff", "parent": 0, "set": {"Name": {"value": "Skiff"}}},
        {"make": "Empty", "set": {"FollowCamera": {"target": "skiff"}, "Flicker": {"after": "skiff"}}}
    ]})"_json);
    CHECK(has(agent.told("find", {{"name", "Lantern"}}), "3 Lantern (Light, Flicker) at 10.00 3.00 0.00\n"));
    CHECK(has(agent.told("find", {{"name", "Skiff"}}), " Skiff at -20.00 0.00 0.00, 1 below it\n"));
    std::vector<EntityId> followers;
    scene.forEach<FollowCamera>([&](EntityId id, const FollowCamera&) { followers.push_back(id); });
    REQUIRE(followers.size() == 1);
    const json follower  = json::parse(agent.told("read", {{"entities", {followers.front().slot()}}}))["components"];
    const uint32_t skiff = follower["FollowCamera"]["target"];
    CHECK(std::string(scene.get<Name>(scene.liveAt(skiff)).value) == "Skiff");
    CHECK(follower["Script"]["behaviors"][0]["properties"]["after"] == skiff);
    CHECK(agent.told("undo") == "Took back 'Brighter'\n");
    const json again = json::parse(agent.told("read", R"({"entities": [3]})"_json))["components"];
    CHECK(again == lamp);

    // The person's own step.
    desk.state.document.selection.select(pier);
    EditorActions::duplicateSelection(desk.ec);
    desk.state.document.commands.endGesture();
    CHECK(has(agent.refused("undo", {{"steps", 2}}), "is the person's: ask them.\n"));
    CHECK(history.undoDepth() == 2);
    EditorActions::undo(desk.ec);
    CHECK(agent.told("undo", {{"steps", 2}}) == "Took back 'A lit pier'\nThere is no step left.\n");
    CHECK(changes(before, desk.sceneText()).empty());
}

TEST("a change that an agent gets wrong leaves the scene as it was, whatever was changed before it in the same call") {
    const fs::path project = openProject();
    std::ofstream(project / "prefabs" / "bare.json") << "{}";
    Bench bench;
    Desk& desk = bench.desk;
    const EntityId pier = placed(desk.scene(), "Pier", {10.0f, 0.0f, 0.0f});
    const EntityId lamp = placed(desk.scene(), "Lamp", {0.0f, 3.0f, 0.0f});
    REQUIRE((pier.slot() == 1 && lamp.slot() == 2));
    HierarchyOperations::setParent(desk.scene(), lamp, pier);
    desk.state.document.selection.select(lamp);
    const std::string before = desk.sceneText();
    Guest agent(desk.ec);

    const auto why = [&](const char* change) {
        const std::string first = R"({"entity": 2, "destroy": true}, {"make": "Cube"}, )";
        const std::string text  = agent.refused("edit", json::parse(R"({"title": "Lamps", "changes": [)" + first + change + "]}"));
        CHECK(has(text, "Change 3: "));
        CHECK(has(text, "Nothing was changed."));
        CHECK(changes(before, desk.sceneText()).empty());
        CHECK(!desk.state.document.commands.canUndo());
        CHECK(!desk.state.document.commands.canRedo());
        CHECK(desk.state.document.selection.active() == lamp);
        return text;
    };
    CHECK(has(why(R"({})"), "one of 'entity', 'make' and 'copy'"));
    CHECK(has(why(R"({"make": "Cube", "entity": 1})"), "one of 'entity', 'make' and 'copy'"));
    CHECK(has(why(R"({"entity": 2})"), "no entity has the number 2"));
    CHECK(has(why(R"({"make": "Lampost"})"), "Point Light"));
    CHECK(has(why(R"({"make": "Empty", "parent": "row"})"), "no earlier change of this call has 'row'"));
    CHECK(has(why(R"({"entity": 1, "set": {"FollowCamera": {"target": "row"}}})"), "no earlier change of this call has 'row'"));
    CHECK(has(why(R"({"entity": 1, "set": {"Flicker": {"after": 4000}}})"), "no entity has the number 4000"));
    CHECK(has(why(R"({"entity": 1, "set": {"Flicker": {"after": true}}})"), "an entity goes by its number"));
    CHECK(has(why(R"({"make": "prefabs/bare.json"})"), "it could not be made: Prefab 'prefabs/bare.json' has no valid 'version'"));
    CHECK(has(why(R"({"entity": 1, "parent": 1})"), "it could not be put there"));
    CHECK(has(why(R"({"entity": 1, "set": {"Lihgt": {}}})"), "no component or behavior is called 'Lihgt'"));
    CHECK(has(why(R"({"entity": 1, "set": {"Light": {"intensty": 3}}})"), "'Light' takes no 'intensty'"));
    CHECK(has(why(R"({"entity": 1, "set": {"Light": {"type": "Neon"}}})"), "Directional, Point, Spot"));
    CHECK(has(why(R"({"entity": 1, "set": {"Transform": {"position": [1, 2]}}})"), "'Transform.position' cannot be [1,2]"));
    CHECK(has(why(R"({"entity": 1, "set": {"Name": "Quay"}})"), "It takes an object with any of: value"));
    CHECK(has(why(R"({"entity": 1, "set": {"Flicker": {"mood": "Odd"}}})"), "Calm, Wild"));
    CHECK(has(why(R"({"entity": 1, "set": {"Script": {}}})"), "a behavior goes by its own name"));
    CHECK(has(why(R"({"entity": 1, "remove": ["Transform"]})"), "cannot be changed so"));
    CHECK(has(why(R"({"entity": 1, "remove": ["Light"]})"), "the entity has no 'Light'"));
    CHECK(has(why(R"({"entity": 1, "remove": ["Flicker"]})"), "the entity has no 'Flicker'"));

    CHECK(has(agent.refused("edit", R"({"title": "Lamps", "changes": [{"entity": true}]})"_json), "an entity goes by its number"));

    CHECK(has(agent.refused("edit", R"({"title": "Lamps", "changes": [{"make": "Empty", "as": "row"}, {"entity": "row", "destroy": true}, {"make": "Cube", "parent": "row"}]})"_json), "'row' was deleted by an earlier change"));

    // While the person drags the gizmo, and while they change a value.
    TransformDrag drag;
    drag.begin(desk.ec, EntityId{}, false);
    CHECK(has(agent.refused("edit", R"({"title": "Lamps", "changes": []})"_json), "The person is changing something"));
    drag.finish(desk.ec);
    desk.state.document.commands.endGesture();
    desk.state.document.commands.beginGesture();
    CHECK(has(agent.refused("edit", R"({"title": "Lamps", "changes": []})"_json), "The person is changing something"));
}

TEST("an error that comes a frame after an agent's change is told to it, and does not stay as one of the person's does") {
    openProject();
    Bench bench;
    Toasts& toasts = bench.desk.state.shell.toasts;
    Guest agent(bench.desk.ec);
    toasts.push(ToastKind::Error, "A door is stuck");
    // The messages are drawn.
    toasts.countDown(0.0f);
    const AgentAnswer done = agent.call("edit", R"({"title": "A pier", "changes": [{"make": "Empty"}]})"_json);
    toasts.push(ToastKind::Error, "A mesh is broken");
    CHECK(has(agent.next(done).text, "The editor says: A mesh is broken\n"));
    toasts.countDown(Toasts::WARNING_SECONDS);
    CHECK(bench.desk.sayings() == std::vector<std::string>{"A door is stuck"});

    // Two that take turns while the game plays fill no answer.
    AgentAnswer plays = agent.call("play", R"({"seconds": 30})"_json);
    for (int frame = 0; frame < 4; ++frame) {
        REQUIRE(plays.later);
        toasts.push(ToastKind::Error, frame % 2 == 0 ? "A lamp is broken" : "A door is broken");
        plays = agent.next(plays);
        toasts.countDown(0.0f);
    }
    bench.desk.stop();
    while (plays.later) plays = agent.next(plays);
    CHECK(has(plays.text, "The editor says: A lamp is broken\nA door is broken\n"));
    CHECK(plays.text.find("A lamp is broken") == plays.text.rfind("A lamp is broken"));
}

TEST("an agent changes the settings of the scene and of the project, each time as one step of undo") {
    openProject();
    Bench bench;
    Desk& desk = bench.desk;
    Guest agent(desk.ec);
    // Past its range already, and the agent does not touch it.
    desk.scene().environment().sky.intensity = 100.0f;
    const auto environment = [&] { return ReflectJson::toJson(desk.scene().environment()); };
    const json before = environment();

    const json told = json::parse(agent.told("settings", R"({"of": "environment", "set": {"weather": {"fog": 0.5}}})"_json));
    CHECK(told["weather"]["fog"] == 0.5);
    CHECK(json::diff(before, environment()) == R"([{"op": "replace", "path": "/weather/fog", "value": 0.5}])"_json);
    CHECK(has(agent.refused("settings", R"({"of": "environment", "set": {"weather": {"thick": 1}}})"_json), "'environment.weather' takes no 'thick'"));

    const std::string clamped = agent.told("settings", R"({"of": "physics", "set": {"gravity": [0, -1000000, 0]}})"_json);
    CHECK(has(clamped, "The editor says: physics: a number past its range was brought back into it\n"));
    CHECK(desk.scene().physics().gravity.y == -Vkm::Physics::MAX_ACCELERATION);

    Project& project = desk.ec.frame.project;
    project.version = "1.2.0";
    const std::string ranged = agent.told("settings", R"({"of": "project", "set": {"name": "Pier", "tickRate": 5000, "actions": {"Jump": ["Space"]}}})"_json);
    CHECK(has(ranged, "The editor says: project: brought back into its range. tickRate is from "));
    CHECK(project.name == "Pier");
    CHECK(project.version == "1.2.0");
    for (const char* wrong : {R"(["Spacebar"])", R"(["Space", "Spacebar"])", R"("Space")"}) {
        CHECK(has(agent.refused("settings", json::parse(std::string(R"({"of": "project", "set": {"actions": {"Jump": )") + wrong + "}}}")), "the action 'Jump' cannot have"));
    }
    REQUIRE(project.actions.size() == 1);
    CHECK(project.actions.front().bindings.size() == 1);

    agent.told("undo", {{"steps", 3}});
    CHECK(environment() == before);
    CHECK(project.name.empty());
    CHECK(project.actions.empty());

    // The world is put back by Stop, and the project's settings are not.
    desk.startPlay();
    CHECK(has(agent.told("settings", R"({"of": "environment", "set": {"weather": {"fog": 0.5}}})"_json), "lasts only until"));
    CHECK(has(agent.refused("settings", R"({"of": "project", "set": {"name": "Pier"}})"_json), "the game plays"));
    desk.stop();
    CHECK(environment() == before);
}

TEST("an agent saves the scene and opens another, but loses no work and writes over no other scene") {
    const fs::path project = openProject();
    Bench bench;
    Desk& desk = bench.desk;
    std::ofstream(project / "scenes" / "harbor.json") << desk.sceneText();
    ScriptModule module;
    Guest agent(desk.ec);
    const auto arrive = [&](AgentAnswer answer) {
        // As the frames that follow do.
        for (int frame = 0; answer.later && frame < 4; ++frame) {
            desk.state.shell.changes.resolve(desk.ec, module);
            desk.ec.frame.sceneChange.update(desk.ec.frame);
            AgentCall call{desk.ec, agent.log};
            answer = answer.later(call);
        }
        CHECK(!answer.later);
        return answer.text;
    };

    const std::string cube = agent.told("edit", R"({"title": "A pier", "changes": [{"make": "Cube", "set": {"Mesh": {"material": "materials/tar.json"}}}]})"_json);
    CHECK(has(cube, " at 0.00 0.00 0.00\n"));
    CHECK(has(cube, "Its Mesh names 'materials/tar.json', which the project does not have\n"));
    CHECK(has(agent.refused("scene", R"({"action": "open", "path": "scenes/harbor.json"})"_json), "not saved"));
    CHECK(has(agent.refused("scene", R"({"action": "save"})"_json), "'path' is missing"));
    CHECK(has(agent.refused("scene", R"({"action": "save", "path": "scenes/harbor.json"})"_json), "is there already"));
    CHECK(has(agent.refused("scene", R"({"action": "save", "path": "../pier.json"})"_json), "is no scene's file"));
    CHECK(has(agent.refused("scene", R"({"action": "save", "path": "project.json"})"_json), "is no scene's file"));
    CHECK(has(agent.told("scene", R"({"action": "save", "path": "scenes/pier.json"})"_json), "Saved scenes/pier.json\nThe editor says: "));
    CHECK(fs::exists(project / "scenes" / "pier.json"));

    CHECK(arrive(agent.call("scene", R"({"action": "open", "path": "scenes/harbor.json"})"_json)) == "Open: scenes/harbor.json\n");
    CHECK(desk.scene().entityCount() == 0);
    CHECK(has(agent.refused("scene", R"({"action": "open", "path": "scenes/quay.json"})"_json), "there is no 'scenes/quay.json'"));
    CHECK(has(arrive(agent.call("scene", R"({"action": "new"})"_json)), "Open: a new scene"));

    // The person's game does not end by it.
    desk.startPlay();
    CHECK(has(agent.refused("scene", R"({"action": "open", "path": "scenes/harbor.json"})"_json), "the game plays"));
    desk.play.togglePause(desk.ec.frame);
    CHECK(has(agent.refused("build", json::object()), "the person plays"));
    desk.stop();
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

    // A tool that takes several frames answers when it is done, and keeps no other agent waiting.
    ScriptModule module;
    std::future<AgentAnswer> opens = std::async(std::launch::async, [&] { return caller.call("helper", "scene", {{"action", "new"}}); });
    while (ec.state.shell.changes.pending() == WorldChange::None) door.update(ec);
    AgentCaller second(project);
    CHECK(!served(std::async(std::launch::async, [&] { return second.call("another", "project", nothing); })).refused);
    CHECK(opens.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout);
    ec.state.shell.changes.resolve(ec, module);
    ec.frame.sceneChange.update(ec.frame);
    CHECK(has(served(std::move(opens)).text, "Open: a new scene"));

    // The preference counts once the world is there.
    ec.opening                        = true;
    ec.state.person.prefs.letAgentsIn = false;
    std::future<AgentAnswer> waits = call();
    door.update(ec);
    CHECK(waits.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout);
    CHECK(door.names().size() == 2);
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
