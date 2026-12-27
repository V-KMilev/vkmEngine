#include "agent/agent_tools.h"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <functional>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include <nlohmann/json.hpp>

#include "actions/create_entity.h"
#include "agent/edit_tools.h"
#include "agent/game_tools.h"
#include "agent/picture_tools.h"
#include "agent/project_tools.h"
#include "agent/scene_tools.h"
#include "base/reflect/reflect.h"
#include "base/utf8.h"
#include "debug/error/engine_error_log.h"
#include "editor_core_context.h"
#include "editor_state.h"
#include "io/json/reflect_json.h"
#include "session/project/build_controller.h"

namespace Vkm::Engine {

namespace {

using nlohmann::json;

// A list has one element in its shape, and a vector or a matrix all of its numbers.
bool hasFixedLength(const json& shape) {
    return shape.size() > 1;
}

// What fits a shape (ReflectJson::shapeOf), as JSON Schema.
json schemaOf(const json& shape) {
    if (const json* names = ReflectJson::enumNames(shape)) return {{"type", "string"}, {"enum", *names}};
    switch (shape.type()) {
        case json::value_t::boolean:         return {{"type", "boolean"}};
        case json::value_t::string:          return {{"type", "string"}};
        case json::value_t::number_unsigned: return {{"type", "integer"}, {"minimum", 0}};
        case json::value_t::number_integer:  return {{"type", "integer"}};
        case json::value_t::number_float:    return {{"type", "number"}};
        default:                             break;
    }
    if (shape.is_array()) {
        json schema = {{"type", "array"}, {"items", schemaOf(shape.front())}};
        if (hasFixedLength(shape)) schema["minItems"] = schema["maxItems"] = shape.size();
        return schema;
    }
    json schema = {{"type", "object"}};
    for (const auto& [key, field] : shape.items()) schema["properties"][key] = schemaOf(field);
    return schema;
}

template<typename Arguments>
json argumentsSchema();

template<typename V>
json schemaOf() {
    if constexpr (Reflect::IsOptional<V>::value)    return schemaOf<typename V::value_type>();
    else if constexpr (Reflect::IsVector<V>::value) return {{"type", "array"}, {"items", schemaOf<typename V::value_type>()}};
    else if constexpr (Reflect::IS_REFLECTED<V>)    return argumentsSchema<V>();
    else if constexpr (std::is_same_v<V, EditTools::EntityWord>) return {{"type", {"integer", "string"}}};
    else                                            return schemaOf(ReflectJson::shapeOf<V>(ReflectJson::PlainData{}));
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

std::string keysOf(const json& shape) {
    std::string keys;
    for (const auto& field : shape.items()) keys += (keys.empty() ? "" : ", ") + field.key();
    return keys;
}

// What fits a shape, for a refusal.
std::string wordsFor(const json& shape) {
    if (const json* names = ReflectJson::enumNames(shape)) {
        std::string list;
        for (const json& name : *names) list += (list.empty() ? "" : ", ") + name.get<std::string>();
        return "one of: " + list;
    }
    switch (shape.type()) {
        case json::value_t::boolean:         return "true or false";
        case json::value_t::string:          return "a text";
        case json::value_t::number_unsigned: return "a whole number, 0 or more";
        case json::value_t::number_integer:  return "a whole number";
        case json::value_t::number_float:    return "a number";
        default:                             break;
    }
    if (shape.is_array()) {
        const std::string count = hasFixedLength(shape) ? " of " + std::to_string(shape.size()) : "";
        return "a list" + count + ", each " + wordsFor(shape.front());
    }
    return shape.empty() ? "an object" : "an object with any of: " + keysOf(shape);
}

bool isOfKind(const json& given, const json& shape) {
    if (const json* names = ReflectJson::enumNames(shape)) return ReflectJson::isOneOf(*names, given);
    switch (shape.type()) {
        case json::value_t::boolean:         return given.is_boolean();
        case json::value_t::string:          return given.is_string();
        case json::value_t::number_unsigned: return given.is_number_unsigned() || (given.is_number_integer() && given.get<int64_t>() >= 0);
        case json::value_t::number_integer:  return given.is_number_integer();
        case json::value_t::number_float:    return given.is_number();
        case json::value_t::null:            return true;
        case json::value_t::array:           return given.is_array() && (!hasFixedLength(shape) || given.size() == shape.size());
        default:                             return given.is_object();
    }
}

std::string shortened(const json& given) {
    constexpr size_t LONGEST = 200;  // In bytes. Enough to know one's own words by.
    const std::string text   = given.dump(-1, ' ', false, json::error_handler_t::replace);
    return text.size() <= LONGEST ? text : text.substr(0, Utf8::fittingPrefix(text, LONGEST)) + "...";
}

template<typename Arguments>
Arguments argumentsIn(json given) {
    // Some agents write null for what they leave out.
    for (auto at = given.begin(); at != given.end();) at = at->is_null() ? given.erase(at) : std::next(at);
    refuseUnfit(given, ReflectJson::shapeOf<Arguments>(ReflectJson::PlainData{}), {});
    Arguments out{};
    Reflect::forEachField(out, [&given](std::string_view name, const auto& value) {
        const bool needed = !Reflect::IsOptional<std::decay_t<decltype(value)>>::value;
        if (needed && !given.contains(name)) throw AgentRefusal("'" + std::string(name) + "' is missing");
    });
    try {
        ReflectJson::loadFields(given, out, ReflectJson::PlainData{});
    } catch (const json::exception& wrong) {
        throw AgentRefusal(wrong.what());
    }
    return out;
}

template<typename Answer, typename Arguments>
Arguments argumentsOf(Answer (*)(AgentCall&, const Arguments&));

// Of a tool that needs no editor.
template<typename Answer, typename Arguments>
Arguments argumentsOf(Answer (*)(const Arguments&));

template<auto TOOL>
AgentTool row(const char* name, bool reads, std::string what, bool files = false) {
    using Arguments = decltype(argumentsOf(TOOL));
    AgentTool tool{name, std::move(what), reads, files, &argumentsSchema<Arguments>};
    if constexpr (std::is_invocable_v<decltype(TOOL), const Arguments&>) {
        tool.alone = [](const json& given) { return AgentAnswer{TOOL(argumentsIn<Arguments>(given))}; };
    } else {
        tool.answer = [](AgentCall& call, const json& given) { return AgentAnswer{TOOL(call, argumentsIn<Arguments>(given))}; };
    }
    return tool;
}

constexpr bool READS      = true;   ///< AgentTool::reads.
constexpr bool CHANGES    = false;
constexpr bool WITH_FILES = true;   ///< AgentTool::files.

std::string kindNames() {
    std::string names;
    for (const EditorActions::EntityKindRow& kind : EditorActions::entityKinds()) names += (names.empty() ? "" : ", ") + std::string(kind.name);
    return names;
}

std::string fitted(std::string text) {
    if (text.size() <= LONGEST_ANSWER) return text;
    const size_t line = text.rfind('\n', LONGEST_ANSWER);
    const size_t kept = line != std::string::npos ? line + 1 : Utf8::fittingPrefix(text, LONGEST_ANSWER);
    const size_t left = text.size() - kept;
    text.resize(kept);
    return text + "(" + std::to_string(left / 1024 + 1) + " KB more are left out: ask for less at once)\n";
}

AgentAnswer done(const AgentTool& tool, const std::function<AgentAnswer()>& work) {
    try {
        return work();
    } catch (const AgentRefusal& refusal) {
        return {refusal.what(), true};
    } catch (const std::exception& failure) {
        reportError("Agent", std::string("the tool '") + tool.name + "'", failure.what());
        return {std::string("The editor failed: ") + failure.what(), true};
    }
}

// Two errors can take turns in every frame of a game.
std::string eachOnce(const std::string& said) {
    std::set<std::string> told;
    std::string once;
    std::istringstream lines(said);
    for (std::string line; std::getline(lines, line);) {
        if (told.insert(line).second) once += line + "\n";
    }
    return once;
}

AgentAnswer finished(AgentAnswer answer, const std::string& said) {
    if (!answer.text.empty() && answer.text.back() != '\n') answer.text += "\n";
    if (!said.empty()) answer.text += "The editor says: " + eachOnce(said);
    answer.text = fitted(std::move(answer.text));
    return answer;
}

// With what the editor told the person meanwhile, who sees it as a message.
AgentAnswer answered(AgentCall& call, const AgentTool& tool, const AgentWork& work, std::string said) {
    Toasts& toasts = call.ec.state.shell.toasts;
    toasts.repeatTo(&said);
    AgentAnswer answer = done(tool, [&] { return work(call); });
    toasts.repeatTo(nullptr);
    if (tool.reads && !answer.later) return finished(std::move(answer), said);

    return {{}, false, [&tool, answer = std::move(answer), said](AgentCall& next) {
        // While code compiles the person works on, and what goes wrong is their own.
        const bool caused = !tool.reads && !next.build.isBusy();
        const std::string heard = said + (caused ? next.ec.state.shell.toasts.collectNewErrors() : "");
        return answer.later ? answered(next, tool, answer.later, heard) : finished(answer, heard);
    }};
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
        row<SceneTools::find>("find", READS,
            "Lists entities of the open scene, a line for each: its number, its name, its components and behaviors, where it stands in the world, how large it is there with all below it, its parent, how many are below it, and its prefab. With 'name', 'component' or 'place' it searches at any depth. Without them it gives one level: the top of the scene, or what is right below 'under'. While the game plays, it lists the running world."),
        row<SceneTools::read>("read", READS,
            "Gives the components of entities with all their values, as the scene's file has them. While the game plays, these are the values of this moment."),
        row<EditTools::edit>("edit", CHANGES,
            std::string("Changes the open scene: makes, copies, moves, sets and deletes entities. The person sees it at once, and all of one call is one step of their undo. When any of the changes cannot be made, none is. While the game plays, it changes the running world alone, until the game opens the scene again or is stopped. The kinds that 'make' knows: ") + kindNames() + ".", WITH_FILES),
        row<EditTools::settings>("settings", CHANGES,
            "Reads a block of settings with all its values, and changes what 'set' names, as one undo step."),
        row<EditTools::undo>("undo", CHANGES,
            "Takes back the newest steps, which are yours or another agent's. It stops at a step of the person."),
        row<EditTools::scene>("scene", CHANGES,
            "Saves the open scene, opens another one or begins a new one. Nothing is on the disk before it is saved."),
        row<GameTools::build>("build", CHANGES,
            "Compiles the game's code and loads it into the editor, with the scene kept as it is, or gives the compiler's errors. It answers when the build is done."),
        row<GameTools::play>("play", CHANGES,
            "Plays the open scene as a player would: starts the game or goes on with it, holds keys and moves the mouse for some seconds, and pauses it again, so the world waits while you think. It tells where the view is and what stands on the game's screen. 'look' shows the picture, and 'find' and 'read' tell what the world is like then. A file that is changed while the game plays counts once it is stopped.", WITH_FILES),
        row<PictureTools::look>("look", READS,
            "Gives a picture of the scene as the person sees it, or of the game while it plays. With 'entity' or 'from' it looks from another place.", WITH_FILES),
        row<ProjectTools::assets>("assets", READS,
            "Lists what the project has to put into a scene, by the names that a scene uses: meshes, materials, textures, sounds, animations, fonts, terrains and prefabs.", WITH_FILES),
        row<ProjectTools::log>("log", READS,
            "What the editor, the build and the game wrote to the log since you last asked, the newest last."),
    };
    return s_tools;
}

void refuseUnfit(const json& given, const json& shape, const std::string& where) {
    const std::string place = where.empty() ? "this tool" : "'" + where + "'";
    if (!isOfKind(given, shape)) throw AgentRefusal(place + " cannot be " + shortened(given) + ". It takes " + wordsFor(shape));
    if (given.is_array()) {
        for (size_t i = 0; i < given.size(); ++i) {
            refuseUnfit(given[i], shape.front(), ReflectJson::childPath(where.c_str(), std::to_string(i)));
        }
    }
    // One without keys, such as that of a map, takes any.
    if (!given.is_object() || shape.empty()) return;
    for (const auto& [key, value] : given.items()) {
        const auto known = shape.find(key);
        if (known == shape.end()) throw AgentRefusal(place + " takes no '" + key + "'. It takes: " + keysOf(shape));
        refuseUnfit(value, *known, ReflectJson::childPath(where.c_str(), key));
    }
}

void letPersonFinish(const EditorCoreContext& ec) {
    if (ec.state.document.commands.inGesture()) throw AgentRefusal("The person is changing something right now. Try again in a moment, and ask them when it stays so.");
}

AgentAnswer runAgentTool(AgentCall& call, const std::string& name, const json& given) {
    const AgentTool* tool = agentToolNamed(name);
    if (!tool) return {"this editor has no tool '" + name + "'", true};
    if (tool->alone) return runAlone(*tool, given);
    return answered(call, *tool, [tool, &given](AgentCall& now) { return tool->answer(now, given); }, {});
}

AgentAnswer runAlone(const AgentTool& tool, const json& given) {
    return finished(done(tool, [&] { return tool.alone(given); }), {});
}

} // namespace Vkm::Engine
