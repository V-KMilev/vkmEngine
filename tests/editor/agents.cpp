// What an AI agent is told, and who gets in.

#define VKM_LOG_CATEGORY "GAME"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "vkm_log/log_file.h"
#include "vkm_platform/input/key.h"
#include "vkm_platform/process/local_connection.h"

#include "actions/edit_actions.h"
#include "actions/editor_commands.h"
#include "actions/prefab_actions.h"
#include "actions/transform_drag.h"
#include "agent/agent_door.h"
#include "agent/agent_tools.h"
#include "agent/mcp_server.h"
#include "base/math/rotation.h"
#include "core/clock.h"
#include "core/frame/arrival/loading_frame.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame_job.h"
#include "core/frame_work.h"
#include "core/graphics.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "decoded_image.h"
#include "ecs/component/light/light.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/follow_camera.h"
#include "ecs/component/scene/name.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "ecs/ui_build.h"
#include "editor_settings.h"
#include "io/asset/asset_loader.h"
#include "io/json/json_file.h"
#include "io/json/reflect_json.h"
#include "io/project/project.h"
#include "io/project/roots.h"
#include "io/scene/scene_serializer.h"
#include "log_tail.h"
#include "resource/asset/material_asset.h"
#include "selection.h"
#include "session/asset/editor_cook.h"
#include "session/play_session.h"
#include "requests.h"
#include "session/project/build_controller.h"
#include "session/project/project_controller.h"
#include "system/render/screenshot.h"
#include "system/script/behavior.h"
#include "system/script/behaviors.h"
#include "toasts.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/world.h"

namespace EditorAgents {

enum class Mood { Calm, Wild, Count };

class Flicker : public Vkm::Engine::Behavior<Flicker> {
    public:
        float                 speed = 1.0f;
        Mood                  mood  = Mood::Calm;
        Vkm::Engine::EntityId after;
};

// Notes what the game hears of its player, on its ticks and from its screen.
class Player : public Vkm::Engine::Behavior<Player> {
    public:
        void onStart() override {
            if (!scene().has<Vkm::Engine::UIElement>(button)) return;
            onClick(button, [this] {
                ++clicks;
                loadScene(next);
            });
        }

        void onFixedUpdate(float) override {
            if (input().held(command(), "Walk"))     ++walked;
            if (input().released(command(), "Walk")) ++letGo;
        }

        void onUpdate(float) override { turned += input().pointerDelta(); }

    public:
        static inline Vkm::Engine::EntityId button;
        static inline std::string           next;
        static inline int                   clicks = 0;
        static inline int                   walked = 0;
        static inline int                   letGo  = 0;
        static inline glm::vec2             turned{0.0f};
};

} // namespace EditorAgents

VKM_ENUM_NAMES(::EditorAgents::Mood, "Calm", "Wild")
VKM_BEHAVIOR(::EditorAgents::Flicker)
    VKM_F(speed, "Blinks a second")
    VKM_F(mood, "How it blinks")
    VKM_F(after, "The lamp that it blinks after")
VKM_REFLECT_END()
VKM_BEHAVIOR(::EditorAgents::Player)
VKM_REFLECT_END()

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

namespace fs = std::filesystem;
using nlohmann::json;

constexpr const char* NEWEST = "2026-07-28";

constexpr auto NO_END = std::chrono::steady_clock::time_point::max();  ///< Of a call that may take as long as it wants.

// No Claude Code runs in the chat.
AgentAnswer hearNothing(const json&) { return {}; }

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
    BuildController    build;

    AgentAnswer call(const std::string& tool, const json& given) {
        AgentCall call{ec, log, build, NO_END};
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
        AgentAnswer answer{"two lamps"};
        if (tool == "look") answer.picture = "/9j/";
        return answer;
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
    const json seen = reply(server, "tools/call", {{"name", "look"}})["result"]["content"];
    CHECK(seen[1] == json({{"type", "image"}, {"data", "/9j/"}, {"mimeType", "image/jpeg"}}));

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
    CHECK(agent.told("find") == "2 of 3 entities at the top of the scene:\n1 Pier at 10.00 0.00 0.00, size 0.00 3.00 0.00, 1 below it\n3 Boat at -20.00 0.00 0.00\n");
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

TEST("what an agent makes is the same wherever the person looks, and whatever they have selected") {
    openProject();
    Bench bench;
    Desk& desk   = bench.desk;
    ViewAim& aim = desk.state.shell.viewAim;
    aim.ray      = {{50.0f, 2.0f, 0.0f}, {0.0f, -1.0f, 0.0f}};
    aim.rotation = Math::fromYawPitch(1.0f, -1.5f);
    aim.known    = true;
    const EntityId canvas = UI::canvas(desk.scene(), "Menu");
    const EntityId title  = UI::text(desk.scene(), canvas, UIElement::at({0.0f, 0.0f}, {0.0f, 0.0f}, {80.0f, 20.0f}), "Title");
    desk.state.document.selection.select(title);
    Guest agent(desk.ec);
    agent.told("edit", R"({"title": "A menu", "changes": [{"make": "Camera"}, {"make": "UI Text"}, {"make": "UI Text"}]})"_json);

    desk.scene().forEach<Camera, Transform>([](EntityId, const Camera&, const Transform& transform) {
        CHECK(transform.position == glm::vec3(0.0f));
        CHECK(transform.rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    });
    std::vector<EntityId> parents;
    desk.scene().forEach<UIText>([&](EntityId id, const UIText&) { parents.push_back(HierarchyOperations::parentOf(desk.scene(), id)); });
    CHECK(parents == std::vector<EntityId>(3, canvas));

    // What comes from a file is turned and scaled with its parent, as a Cube is.
    const EntityId post = placed(desk.scene(), "Post", {5.0f, 0.0f, 0.0f});
    REQUIRE(EditorActions::saveAsPrefab(desk.ec, post));
    desk.state.document.commands.endGesture();
    const EntityId row = placed(desk.scene(), "Row", {0.0f, 0.0f, 5.0f});
    desk.scene().get<Transform>(row).rotation = Math::fromYawPitch(1.0f, 0.0f);
    desk.scene().get<Transform>(row).scale    = glm::vec3(2.0f);
    agent.told("edit", {{"title", "A row"}, {"changes", {{{"make", "prefabs/Post.json"}, {"parent", row.slot()}}, {{"make", "Cube"}, {"parent", row.slot()}}}}});
    for (EntityId child = desk.scene().get<Hierarchy>(row).firstChild(); child; child = desk.scene().get<Hierarchy>(child).nextSibling()) {
        const Transform& own = desk.scene().get<Transform>(child);
        CHECK(own.position == glm::vec3(0.0f));
        CHECK(own.rotation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
        CHECK(own.scale == glm::vec3(1.0f));
    }
}

TEST("a scale that an agent sets resizes the collider, but not one that it sets with it") {
    openProject();
    Bench bench;
    Guest agent(bench.desk.ec);
    agent.told("edit", R"({"title": "Two floors", "changes": [
        {"make": "Cube", "as": "floor", "set": {"Collider": {}}},
        {"entity": "floor", "set": {"Transform": {"scale": [10, 1, 10]}}},
        {"make": "Cube", "set": {"Transform": {"scale": [10, 1, 10]}, "Collider": {"parts": [{"halfExtents": [5, 0.5, 5]}]}}}
    ]})"_json);
    std::vector<glm::vec3> sizes;
    bench.desk.scene().forEach<Collider>([&](EntityId, const Collider& collider) { sizes.push_back(collider.parts.front().halfExtents); });
    REQUIRE(sizes.size() == 2);
    CHECK(sizes[0] == glm::vec3(5.0f, 0.5f, 5.0f));
    CHECK(sizes[1] == sizes[0]);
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
    CHECK(has(clamped, "The editor says: physics: brought back into its range. gravity is from -"));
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
            answer = agent.next(answer);
        }
        CHECK(!answer.later);
        return answer.text;
    };

    const std::string cube = agent.told("edit", R"({"title": "A pier", "changes": [{"make": "Cube", "set": {"Mesh": {"material": "materials/tar.json"}}}]})"_json);
    CHECK(has(cube, " at 0.00 0.00 0.00, size 1.00 1.00 1.00\n"));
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
    AgentDoor door(hearNothing);
    BuildController build;
    AgentCaller caller(project);
    const json nothing = json::object();
    const auto call    = [&] { return std::async(std::launch::async, [&] { return caller.call("helper", "project", nothing); }); };
    const auto served = [&](std::future<AgentAnswer> answer) {
        while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) door.update(ec, build);
        return answer.get();
    };
    door.update(ec, build);
    CHECK(has(served(call()).text, "Preferences > AI Agents"));

    ec.state.person.prefs.letAgentsIn = true;
    door.update(ec, build);
#if !defined(_WIN32)
    CHECK(fs::status(EditorSettings::agentDoors()).permissions() == fs::perms::owner_all);
#endif
    CHECK(has(served(call()).text, project.generic_string()));
    CHECK(door.names() == std::vector<std::string>{"helper"});
    CHECK(has(AgentCaller(project.parent_path()).call("another", "project", nothing).text, "No editor has this project open"));

    // A tool that takes several frames answers when it is done, and keeps no other agent waiting.
    ScriptModule module;
    std::future<AgentAnswer> opens = std::async(std::launch::async, [&] { return caller.call("helper", "scene", {{"action", "new"}}); });
    while (ec.state.shell.changes.pending() == WorldChange::None) door.update(ec, build);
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
    door.update(ec, build);
    CHECK(waits.wait_for(std::chrono::milliseconds(20)) == std::future_status::timeout);
    CHECK(door.names().size() == 2);
    ec.opening = false;
    const AgentAnswer sentAway = served(std::move(waits));
    CHECK(sentAway.refused);
    CHECK(has(sentAway.text, "sent you away"));
    CHECK(door.names().empty());
    CHECK(fs::is_empty(EditorSettings::agentDoors()));
}

TEST("an agent that goes on after the person has opened another scene is told so, and changes nothing there by the numbers it knew") {
    const fs::path project = openProject();
    Bench bench;
    EditorCoreContext& ec = bench.desk.ec;
    ec.state.project.open             = true;
    ec.state.person.prefs.letAgentsIn = true;
    ec.state.document.path            = (project / "scenes" / "pier.json").string();
    const EntityId lamp = placed(bench.desk.scene(), "Lamp", glm::vec3(0.0f));
    AgentDoor door(hearNothing);
    BuildController build;
    AgentCaller caller(project);
    const auto told = [&](const char* tool, const json& given) {
        std::future<AgentAnswer> answer = std::async(std::launch::async, [&] { return caller.call("helper", tool, given); });
        while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {
            ec.state.project.cook->update(ec);
            door.update(ec, build);
        }
        return answer.get();
    };
    const json goes = {{"title", "Lamps"}, {"changes", json::array({{{"entity", lamp.slot()}, {"destroy", true}}})}};
    door.update(ec, build);
    CHECK(!has(told("find", json::object()).text, "The open scene is"));

    ec.state.document.path = (project / "scenes" / "harbor.json").string();
    const AgentAnswer held = told("edit", goes);
    CHECK(held.refused);
    CHECK(has(held.text, "The open scene is 'scenes/harbor.json' now"));
    CHECK(bench.desk.scene().entityCount() == 1);
    CHECK(!told("edit", goes).refused);
    CHECK(bench.desk.scene().entityCount() == 0);

    // What only looks does its work and says so too.
    ec.state.document.path.clear();
    const AgentAnswer looked = told("find", json::object());
    CHECK(!looked.refused);
    CHECK(has(looked.text, "The open scene is a new one now"));
}

TEST("a file that an agent has just written is there for its next call") {
    const fs::path project = openProject();
    Bench bench;
    EditorCoreContext& ec = bench.desk.ec;
    ec.state.project.open             = true;
    ec.state.person.prefs.letAgentsIn = true;
    AgentDoor door(hearNothing);
    BuildController build;
    AgentCaller caller(project);
    const auto assets = [&] {
        std::future<AgentAnswer> answer = std::async(std::launch::async, [&] { return caller.call("helper", "assets", {{"kind", "material"}}); });
        // No time passes in these frames, so the editor's own look, once a second, is never due.
        while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {
            ec.state.project.cook->update(ec);
            door.update(ec, build);
        }
        return answer.get().text;
    };
    door.update(ec, build);
    CHECK(assets() == "The project has none.\n");

    fs::create_directories(project / "assets");
    std::ofstream(project / "assets" / "red.material") << R"({"albedo": [1, 0, 0, 1]})";
    CHECK(assets() == "material, 1:\n  assets/red.material\n");

    // The game plays with the files as they were, so nothing looks at them, and the call does not wait for it.
    bench.desk.startPlay();
    std::ofstream(project / "assets" / "blue.material") << "{}";
    CHECK(assets() == "material, 1:\n  assets/red.material\n");
    bench.desk.stop();

    // One that the scene has and that does not cook any more is named until it is mended, whichever look found it first.
    REQUIRE(loadAsset<MaterialAsset>("assets/red.material", bench.desk.resources()));
    std::ofstream(project / "assets" / "red.material") << "{";
    for (int call = 0; call < 2; ++call) CHECK(has(assets(), "do not cook: assets/red.material."));
    CHECK(bench.desk.said("1 asset(s) changed on disk do not cook"));
    std::ofstream(project / "assets" / "red.material") << "{}";
    CHECK(!has(assets(), "do not cook"));
    CHECK(!bench.desk.said("do not cook"));
}

TEST("a game stands still when the agent that plays it has gone or is sent away") {
    const fs::path project = openProject();
    Bench bench;
    EditorCoreContext& ec = bench.desk.ec;
    ec.state.project.open             = true;
    ec.state.person.prefs.letAgentsIn = true;
    AgentDoor door(hearNothing);
    BuildController build;
    door.update(ec, build);
    json file;
    REQUIRE(readJsonFile(fs::directory_iterator(EditorSettings::agentDoors())->path(), file, "A door"));
    const auto gone = [&](const std::function<void(Vkm::Platform::LocalConnection&)>& leave) {
        const auto agent = Vkm::Platform::LocalConnection::connect(file["port"], file["word"].get<std::string>(), 1024);
        REQUIRE(agent);
        agent->send(R"({"agent": "helper", "tool": "play", "given": {"seconds": 30}})");
        while (!ec.frame.chrome.hands) {
            ec.state.project.cook->update(ec);
            door.update(ec, build);
        }
        CHECK(!ec.frame.clock.isPaused());
        leave(*agent);
        while (ec.frame.chrome.hands) door.update(ec, build);
        CHECK(ec.play.isPlaying());
        CHECK(ec.frame.clock.isPaused());
    };
    gone([](Vkm::Platform::LocalConnection& agent) { agent.close(); });
    gone([&](Vkm::Platform::LocalConnection&) { ec.state.person.prefs.letAgentsIn = false; });
    bench.desk.stop();
}

TEST("an agent finds the editor that was opened last, past the files that a crash left") {
    const fs::path project = openProject();
    Bench bench;
    EditorCoreContext& ec = bench.desk.ec;
    ec.state.project.open             = true;
    ec.state.person.prefs.letAgentsIn = true;
    AgentDoor door(hearNothing);
    BuildController build;
    door.update(ec, build);
    // Nobody has the port of one any more, and another program has that of the other.
    Vkm::Platform::LocalListener stranger("gone", 1024);
    for (const uint16_t port : {uint16_t(1), stranger.port()}) {
        const fs::path stale = EditorSettings::agentDoors() / (std::to_string(port) + ".json");
        json left = {{"project", project.generic_string()}, {"port", port}, {"word", "gone"}, {"greeting", "Come in"}};
        REQUIRE(writeJsonFile(stale, left, "A door"));
        fs::last_write_time(stale, fs::last_write_time(stale) + std::chrono::seconds(1));
    }
    bool called = false;
    const auto refused = [&](const auto& where) {
        std::future<AgentAnswer> answer = std::async(std::launch::async, [&] { return AgentCaller(where).call("helper", "project", json::object()); });
        while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) {
            door.update(ec, build);
            if (const auto caller = stranger.accept()) {
                caller->send("HTTP/1.1 400 Bad Request");
                called = true;
            }
        }
        return answer.get().refused;
    };
    CHECK(!refused(project));
    CHECK(std::exchange(called, false));
    // One of this editor's own knocks at no other door.
    CHECK(!refused(door.port()));
    CHECK(!called);
}

namespace {

struct Asked {
    std::string tool;
    json        given;
};

// Has an agent make some calls one after another at the editor over a running game, as the frames go by.
class Session {
    public:
        explicit Session(std::vector<Asked> calls) : m_calls(std::move(calls)) {}
        ~Session() = default;

        Session(const Session& other) = delete;
        Session& operator=(const Session& other) = delete;

        Session(Session && other) = delete;
        Session& operator=(Session && other) = delete;

    public:
        // The part of a frame that is the agent's. It returns true once every call is answered.
        bool update(EditorCoreContext& ec) {
            if (!m_guest) m_guest.emplace(ec);
            m_guest->build.update(ec.state, {});
            AgentCall call{ec, m_guest->log, m_guest->build, NO_END};
            const Asked& asked = m_calls[m_answers.size()];
            AgentAnswer answer = m_work ? m_work(call) : runAgentTool(call, asked.tool, asked.given);
            m_work = std::move(answer.later);
            if (!m_work) m_answers.push_back(std::move(answer));
            return m_answers.size() == m_calls.size();
        }

        const std::vector<AgentAnswer>& answers() const { return m_answers; }

    private:
        std::vector<Asked>       m_calls;
        std::vector<AgentAnswer> m_answers;
        std::optional<Guest>     m_guest;
        AgentWork                m_work;
};

constexpr int MOST_FRAMES = 1000000;  ///< The frames of a game without a window take no time.

} // namespace

TEST("an agent plays with keys and a pointer of its own, and the game waits between its calls") {
    using EditorAgents::Player;
    Game game;
    EditorHost& editor = EditorHost::on(game);
    openProject();
    HostChrome& chrome = game.engine().chrome();
    chrome.viewport = {100, 50, 1280, 720};
    game.engine().input().setActions({{"Walk", {InputBinding::key(Vkm::Platform::Key::W)}}});
    {
        Scene harbor;
        UI::text(harbor, UI::canvas(harbor, "Harbor"), UIElement::at({0.0f, 0.0f}, {40.0f, 40.0f}, {200.0f, 60.0f}), "Welcome");
        Player::next = "scenes/harbor.json";
        fs::create_directories(Roots::scenes());
        REQUIRE(SceneSerializer::save(harbor, game.resources(), (Roots::scenes() / "harbor.json").string()));
    }
    Scene& scene = game.scene();
    addBehavior<Player>(scene, scene.createEntity());
    const EntityId screen = UI::canvas(scene, "Menu");
    Player::button = UI::button(scene, screen, UIElement::at({0.0f, 0.0f}, {40.0f, 40.0f}, {200.0f, 60.0f}), "Begin");
    const uint32_t button = Player::button.slot();

    Session agent({
        {"play", {{"point", button}}},
        {"play", {{"seconds", 0}}},
        {"play", {{"hold", {"Jump"}}}},
        {"play", {{"seconds", 0.1f}, {"hold", {"W"}}, {"mouse", {30, -12}}}},
        {"play", {{"seconds", 0.05f}, {"hold", {"Left mouse"}}, {"point", button}}},
        {"play", {{"stop", true}}},
        {"play", {{"stop", true}}},
    });
    // With one, a scene loads for some frames, as in the editor.
    const LoadingFrame cover;
    std::vector<int> walked;  // For how many ticks, once each call was answered.
    bool rests = true;
    const int answered = game.runUntil(MOST_FRAMES, [&](int) {
        editor.desk().ec.frame.loading = &cover;
        const size_t before = agent.answers().size();
        const bool done     = agent.update(editor.desk().ec);
        // The person rests a hand on the same key meanwhile, and the game hears nothing of it.
        game.engine().device().setKey(Vkm::Platform::Key::W, chrome.hands != nullptr);
        // The person leaves the game's own view to look round whenever the agent is done, and the agent plays on in it.
        if (agent.answers().size() != before) editor.desk().play.setEjected(true);
        chrome.viewTaken = editor.desk().play.isEjected();
        if (agent.answers().size() == before) return done;
        walked.push_back(Player::walked);
        // Nobody's hands are at the game between two calls, and it stands still.
        rests = rests && !chrome.hands && game.clock().isPaused();
        return done;
    }, 0);
    REQUIRE(answered > 0);
    const std::vector<AgentAnswer>& said = agent.answers();

    CHECK(said[0].refused);
    CHECK(has(said[0].text, "does not play yet"));
    CHECK(has(said[1].text, "It is paused now"));
    CHECK(has(said[1].text, " Begin\n"));
    CHECK(said[2].refused);
    CHECK(has(said[2].text, "'Jump'"));
    CHECK(has(said[3].text, "Played 0.1"));
    CHECK(walked[3] > walked[2]);
    CHECK(Player::letGo == 1);
    CHECK(glm::distance(Player::turned, glm::vec2(30.0f, -12.0f)) < 0.01f);
    CHECK(walked[4] == walked[3]);
    CHECK(Player::clicks == 1);
    // What the click led to is there with its answer.
    CHECK(has(said[4].text, " Welcome\n"));
    CHECK(!has(said[4].text, " Begin\n"));
    CHECK(has(said[5].text, "stopped"));
    CHECK(said[6].refused);
    CHECK(rests);
    CHECK(!editor.desk().play.isPlaying());
}

namespace {

// Answers the call as the frames go by, with what @p frame does in each of them.
AgentAnswer finished(Guest& agent, AgentAnswer answer, const std::function<void()>& frame) {
    while (answer.later) {
        frame();
        answer = agent.next(answer);
    }
    return answer;
}

// Work with a piece left in every frame, as while the clouds are drawn.
struct Unfinished {
    std::optional<FrameJob::Piece> next() { return FrameJob::Piece{}; }
    uint64_t run(uint64_t) { return 0; }
};

DecodedImage pictureIn(const AgentAnswer& answer) {
    constexpr std::string_view DIGITS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const fs::path file = scratch() / "seen.jpg";
    std::ofstream out(file, std::ios::binary);
    uint32_t bits = 0;
    int count     = 0;
    for (const char digit : answer.picture.substr(0, answer.picture.find('='))) {
        bits = bits << 6 | static_cast<uint32_t>(DIGITS.find(digit));
        count += 6;
        if (count < 8) continue;
        count -= 8;
        out.put(static_cast<char>(bits >> count & 0xFFu));
    }
    out.close();
    return decodeImageRGBA(file.string());
}

} // namespace

TEST("an agent sees a place in the scene, and the person's view comes back from it") {
    openProject();
    Bench bench;
    EditorContext& ec   = bench.desk.ec;
    const EntityId boat = placed(bench.desk.scene(), "Boat", {-20.0f, 0.0f, 0.0f});
    const EntityId rule = bench.desk.scene().createEntity();
    // As the engine does once the light and the clouds are there.
    ec.frame.readiness.rests = true;
    Guest agent(ec);
    const EditorViewpoint persons = ec.cameraController.viewpoint();
    EditorViewpoint there;
    fs::path file;
    // The engine draws a sky of red over a sea of blue, twice as wide as an agent sees.
    const auto draw = [&] {
        const std::string asked = ec.frame.graphics.consumeScreenshotRequest();
        if (asked.empty()) return;
        file  = asked;
        there = ec.cameraController.viewpoint();
        std::vector<uint8_t> rgb;
        for (int row = 0; row < 1024; ++row) {
            for (int column = 0; column < 2048; ++column) rgb.insert(rgb.end(), {uint8_t(row < 512 ? 255 : 0), uint8_t(0), uint8_t(row < 512 ? 0 : 255)});
        }
        REQUIRE(writeScreenshotFile(asked, 2048, 1024, rgb));
    };

    const AgentAnswer placeSeen = finished(agent, agent.call("look", {{"entity", boat.slot()}}), draw);
    CHECK(!placeSeen.refused);
    CHECK(ec.pictured == Pictured::Place);
    CHECK(glm::distance(there.position + there.focus * Math::computeForward(Math::fromYawPitch(there.yaw, there.pitch)), glm::vec3(-20.0f, 0.0f, 0.0f)) < 0.01f);
    CHECK(ec.cameraController.viewpoint().position == persons.position);
    CHECK(ec.cameraController.viewpoint().yaw == persons.yaw);
    CHECK(!fs::exists(file));
    const DecodedImage picture = pictureIn(placeSeen);
    REQUIRE(picture.width == 1024);
    REQUIRE(picture.height == 512);
    const auto texel = [&picture](size_t column, size_t row) { return &picture.pixels[(row * picture.width + column) * 4]; };
    CHECK(texel(512, 100)[0] != texel(512, 400)[0]);

    const AgentAnswer viewSeen = finished(agent, agent.call("look", json::object()), draw);
    CHECK(ec.pictured == Pictured::View);
    CHECK(there.position == persons.position);
    CHECK(has(viewSeen.text, "The view is at"));

    // The person's view leaves them only once the light is made.
    ec.frame.readiness.uploads = 1;
    AgentAnswer early = agent.call("look", {{"entity", boat.slot()}});
    CHECK(ec.cameraController.viewpoint().position == persons.position);
    ec.frame.readiness.uploads = 0;
    CHECK(!pictureIn(finished(agent, std::move(early), draw)).pixels.empty());
    CHECK(there.position != persons.position);

    // While the light or the clouds are on their way there is no picture, but for one at a place, where the clouds are drawn anew, and one of a running game, which never rests.
    const auto isAsked = [&] { return !ec.frame.graphics.consumeScreenshotRequest().empty(); };
    const auto isSeen = [&] {
        agent.call("look", json::object());
        return isAsked();
    };
    CHECK(isSeen());
    AgentAnswer away = agent.call("look", {{"entity", boat.slot()}});
    ec.frame.readiness.rests = false;
    agent.next(away);
    CHECK(isAsked());
    away = {};
    CHECK(!isSeen());
    bench.desk.play.play(ec.frame, ec.state);
    CHECK(isSeen());
    bench.desk.stop();
    ec.frame.readiness.rests = true;

    // Nor is there one while the frame's work is not done, or behind the loading screen.
    Unfinished clouds;
    FrameLane lane;
    lane.add({clouds, &Unfinished::next, &Unfinished::run}, 0, "clouds");
    ec.frame.work.run(lane);
    CHECK(!isSeen());
    beginWork(ec.frame);
    LoadingFrame cover;
    cover.opacity    = 0.5f;
    ec.frame.loading = &cover;
    CHECK(!isSeen());
    ec.frame.loading = nullptr;

    // Stop puts the world back, and the person's view comes back all the same.
    bench.desk.startPlay();
    AgentAnswer played = agent.call("look", {{"entity", boat.slot()}});
    CHECK(ec.cameraController.viewpoint().position != persons.position);
    bench.desk.stop();
    finished(agent, std::move(played), draw);
    CHECK(ec.cameraController.viewpoint().position == persons.position);

    // Another agent looks from somewhere else meanwhile, and gets its picture after this one.
    Guest other(ec);
    AgentAnswer first  = agent.call("look", {{"entity", boat.slot()}});
    AgentAnswer second = other.call("look", {{"from", {0, 5, 0}}, {"at", {0, 0, 0}}});
    const glm::vec3 looked = ec.cameraController.viewpoint().position;
    second = finished(other, std::move(second), [&] {
        if (!first.later) return draw();
        CHECK((ec.cameraController.viewpoint().position == looked || !ec.frame.graphics.consumeScreenshotRequest().empty()));
        first = finished(agent, std::move(first), draw);
    });
    CHECK(!pictureIn(first).pixels.empty());
    CHECK(there.position == glm::vec3(0.0f, 5.0f, 0.0f));
    CHECK(!pictureIn(second).pixels.empty());
    CHECK(ec.cameraController.viewpoint().position == persons.position);

    CHECK(has(agent.refused("look", {{"at", {0, 0, 0}}}), "'at' needs 'from'"));
    CHECK(has(agent.refused("look", {{"from", {0, 0, 0}}}), "'from' needs"));
    CHECK(has(agent.refused("look", {{"from", {0, 0, 0}}, {"at", {0, 0, 0}}}), "the same place"));
    CHECK(has(agent.refused("look", {{"entity", rule.slot()}}), "nowhere in the world"));
}

TEST("an agent builds the game's code, waits for a build that goes on, and is told why one failed") {
    const fs::path project = openProject();
    Bench bench;
    EditorContext& ec = bench.desk.ec;
    ec.state.project.open = true;
    Guest agent(ec);
    const auto frame = [&] { agent.build.update(ec.state, {}); };
    std::ofstream(project / "project.json") << "{}";

    AgentAnswer first = agent.call("build", json::object());
    frame();
    // What goes wrong for the person while code compiles is their own.
    Toasts& toasts = ec.state.shell.toasts;
    toasts.push(ToastKind::Error, "A door is stuck");
    first = agent.next(first);
    CHECK(toasts.shown().back().remaining == Toasts::ERROR_SECONDS);
    toasts.dismiss(0);
    // The person's own build, or another agent's, may have missed what the agent wrote last. So it waits, and then has its own.
    AgentCall late{ec, agent.log, agent.build, {}};
    CHECK(has(agent.next(runAgentTool(late, "build", json::object())).text, "The build still goes on."));
    const AgentAnswer second = finished(agent, agent.call("build", json::object()), frame);
    CHECK(!second.refused);
    CHECK(has(second.text, "The code is built and loaded. Its behaviors:"));
    CHECK(has(second.text, "Flicker"));
    CHECK(finished(agent, std::move(first), frame).text == second.text);
    CHECK(agent.build.runs() == 2);

    // Nor does it begin one of its own in the game that the person plays by then.
    agent.call("build", json::object());
    frame();
    AgentAnswer waits = agent.call("build", json::object());
    bench.desk.play.play(ec.frame, ec.state);
    waits = finished(agent, std::move(waits), frame);
    CHECK(waits.refused);
    CHECK(has(waits.text, "the person plays the game right now"));
    CHECK(agent.build.runs() == 3);
    bench.desk.stop();

    std::ofstream(project / "project.json") << "{";
    const AgentAnswer broken = finished(agent, agent.call("build", json::object()), frame);
    CHECK(broken.refused);
    CHECK(has(broken.text, "The code does not build:\n"));
    CHECK(has(broken.text, "project.json"));

    // Code that is built and does not load.
    std::ofstream(project / "project.json") << "{}";
    ScriptModule none;
    ec.state.shell.changes.request(WorldChange::ReloadCode);
    ec.state.shell.changes.resolve(ec, none);
    const AgentAnswer unloaded = finished(agent, agent.call("build", json::object()), frame);
    CHECK(unloaded.refused);
    CHECK(has(unloaded.text, "could not be loaded"));

    // The same where it did not load as its project opened.
    fs::create_directories(Roots::gameplayModule().parent_path());
    std::ofstream(Roots::gameplayModule()) << "no library";
    REQUIRE(ProjectController::open(ec, none, project.string(), ProjectController::OpenKind::Requested));
    CHECK(has(finished(agent, agent.call("build", json::object()), frame).text, "could not be loaded. Read 'log' with level 'Warning': it has "));

    ec.state.shell.requests.post(VkmRun{{"cook", project.string()}, {}, {}});
    frame();
    CHECK(has(agent.refused("build", json::object()), "is running for the person"));
}

TEST("a build that an agent asks for leaves the person where they are, until they ask for one too") {
    const fs::path project = openProject();
    Bench bench;
    EditorContext& ec = bench.desk.ec;
    Toasts& toasts    = ec.state.shell.toasts;
    ec.state.project.open = true;
    Guest agent(ec);
    // The messages of the frame before are drawn first.
    const auto frame = [&] {
        toasts.countDown(0.0f);
        agent.build.update(ec.state, {});
    };
    std::ofstream(project / "project.json") << "{";
    CHECK(finished(agent, agent.call("build", json::object()), frame).refused);
    CHECK(!ec.state.shell.requests.consume<ConsoleView>());
    REQUIRE(toasts.shown().size() == 1);
    CHECK(toasts.shown().front().remaining == Toasts::WARNING_SECONDS);

    AgentAnswer waits = agent.call("build", json::object());
    frame();
    REQUIRE(runCommand(ec, EditorCommand::Build));
    finished(agent, std::move(waits), frame);
    CHECK(ec.state.shell.requests.consume<ConsoleView>() == ConsoleView::Build);
    CHECK(toasts.shown().back().remaining == Toasts::ERROR_SECONDS);
    // The message of the first one went with what it pointed to.
    const std::vector<std::string> said = bench.desk.sayings();
    CHECK(std::count_if(said.begin(), said.end(), [](const std::string& words) { return has(words, "vkm build failed"); }) == 1);
}
