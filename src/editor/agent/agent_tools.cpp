#include "agent/agent_tools.h"

#include <algorithm>
#include <exception>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include "agent/project_tools.h"
#include "agent/scene_tools.h"
#include "base/reflect/enum_names.h"
#include "base/reflect/reflect.h"
#include "base/utf8.h"
#include "debug/error/engine_error_log.h"
#include "io/json/reflect_json.h"
#include "session/project/build_controller.h"

namespace Vkm::Engine {

namespace {

using nlohmann::json;

// What values a V takes, as JSON Schema.
template<typename V>
json schemaOf() {
    if constexpr (Reflect::IsOptional<V>::value) {
        return schemaOf<typename V::value_type>();
    } else if constexpr (Reflect::IsVector<V>::value) {
        return {{"type", "array"}, {"items", schemaOf<typename V::value_type>()}};
    } else if constexpr (std::is_same_v<V, glm::vec3>) {
        return {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    } else if constexpr (std::is_enum_v<V>) {
        return {{"type", "string"}, {"enum", Reflect::EnumNames<V>::values}};
    } else if constexpr (std::is_same_v<V, std::string>) {
        return {{"type", "string"}};
    } else if constexpr (std::is_integral_v<V> && !std::is_same_v<V, bool>) {
        return {{"type", "integer"}};
    } else {
        static_assert(std::is_floating_point_v<V>, "an argument of this type needs a JSON Schema");
        return {{"type", "number"}};
    }
}

template<typename Arguments>
json argumentsSchema() {
    json properties = json::object();
    json required   = json::array();
    const auto add = [&](const auto& field) {
        using V = std::decay_t<decltype(std::declval<Arguments>().*(field.ptr))>;
        json described = schemaOf<V>();
        described["description"] = field.tip;
        properties[std::string(field.name)] = std::move(described);
        if (!Reflect::IsOptional<V>::value) required.push_back(field.name);
    };
    std::apply([&](const auto&... field) { (add(field), ...); }, Reflect::Traits<Arguments>::fields());
    return {
        {"type", "object"},
        {"properties", std::move(properties)},
        {"required", std::move(required)},
        {"additionalProperties", false},
    };
}

// An agent hears of what does not read, where a file would keep its default.
struct FromAgent : ReflectJson::PlainData {
    void unknownName(const std::string& name) const { throw AgentRefusal("nothing is called '" + name + "' there"); }
};

template<typename V>
void readArgument(const json& given, const std::string& name, V& value) {
    const auto at = given.find(name);
    if (at == given.end()) {
        if (!Reflect::IsOptional<V>::value) throw AgentRefusal("'" + name + "' is missing");
        return;
    }
    try {
        ReflectJson::valueFromJson(*at, value, FromAgent{}, name.c_str());
    } catch (const json::exception&) {
        throw AgentRefusal("'" + name + "' cannot be " + at->dump());
    } catch (const AgentRefusal& refusal) {
        throw AgentRefusal("'" + name + "': " + refusal.what());
    }
}

template<typename Arguments>
Arguments argumentsIn(const json& given) {
    Arguments out{};
    std::string names;
    std::set<std::string_view> known;
    Reflect::forEachField(out, [&](std::string_view name, auto& value) {
        known.insert(name);
        names += (names.empty() ? "" : ", ") + std::string(name);
        readArgument(given, std::string(name), value);
    });
    for (const auto& [key, value] : given.items()) {
        if (known.count(key) == 0) throw AgentRefusal("there is no '" + key + "'; this tool takes: " + (names.empty() ? "nothing" : names));
    }
    return out;
}

template<typename Arguments>
Arguments argumentsOf(std::string (*)(AgentCall&, const Arguments&));

// Of a tool that needs no editor.
template<typename Answer, typename Arguments>
Arguments argumentsOf(Answer (*)(const Arguments&));

template<auto TOOL>
AgentTool row(const char* name, const char* what) {
    using Arguments = decltype(argumentsOf(TOOL));
    return {name, what, &argumentsSchema<Arguments>, [](AgentCall& call, const json& given) {
        return TOOL(call, argumentsIn<Arguments>(given));
    }};
}

std::string fitted(std::string text) {
    if (text.size() <= LONGEST_ANSWER) return text;
    const size_t line = text.rfind('\n', LONGEST_ANSWER);
    const size_t kept = line != std::string::npos ? line + 1 : Utf8::fittingPrefix(text, LONGEST_ANSWER);
    const size_t left = text.size() - kept;
    text.resize(kept);
    return text + "(" + std::to_string(left / 1024 + 1) + " KB more are left out: ask for less at once)\n";
}

} // namespace

const AgentTool* agentToolNamed(const std::string& name) {
    const std::vector<AgentTool>& tools = agentTools();
    const auto tool = std::find_if(tools.begin(), tools.end(), [&name](const AgentTool& one) { return one.name == name; });
    return tool != tools.end() ? &*tool : nullptr;
}

const std::vector<AgentTool>& agentTools() {
    static const std::vector<AgentTool> s_tools = {
        row<ProjectTools::project>("project", READS,
            "Where things stand: the project's folder, its scenes and the open one, what the person has selected, the behaviors in its code, whether the game plays, and the last errors. Begin with it, and ask again when the person speaks of 'this'."),
        row<ProjectTools::manual>("manual", READS,
            "Reads the engine's manual, or searches it. Without arguments it gives the first page, which says where everything is. Every component with its fields, ranges and meanings is in the page 'reference/components', and the settings are in 'reference/settings': ask for one section of them. Read how a thing is done here before you write code or change a scene."),
        row<SceneTools::find>("find",
            "Lists the entities of the open scene, a line for each: its number, its name, its components and behaviors, where it stands in the world, its parent and its prefab. While the game plays, it lists the running world."),
        row<SceneTools::read>("read",
            "Gives the components of entities with all their values, as the scene's file has them. While the game plays, these are the values of this moment."),
        row<ProjectTools::assets>("assets",
            "Lists what the project has to put into a scene, by the names that a scene uses: meshes, materials, textures, sounds, animations, fonts, terrains and prefabs."),
        row<ProjectTools::log>("log",
            "What the editor, the build and the game wrote to the log since you last asked, the newest last."),
    };
    return s_tools;
}

AgentAnswer runAgentTool(AgentCall& call, const std::string& name, const json& given) {
    const std::vector<AgentTool>& tools = agentTools();
    const auto tool = std::find_if(tools.begin(), tools.end(), [&name](const AgentTool& one) { return one.name == name; });
    if (tool == tools.end()) return {"this editor has no tool '" + name + "'", true};
    try {
        return {fitted(tool->answer(call, given))};
    } catch (const AgentRefusal& refusal) {
        return {fitted(refusal.what()), true};
    } catch (const std::exception& failure) {
        reportError("Agent", "the tool '" + name + "'", failure.what());
        return {std::string("The editor failed: ") + failure.what(), true};
    }
}

} // namespace Vkm::Engine
