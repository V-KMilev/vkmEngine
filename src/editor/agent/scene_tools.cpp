#include "agent/scene_tools.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/agent_tools.h"
#include "core/frame_context.h"
#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/script/script_component.h"
#include "ecs/hierarchy_operations.h"
#include "ecs/scene.h"
#include "editor_core_context.h"
#include "entity_labels.h"
#include "io/json/json_file.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_mapping.h"
#include "io/scene/held_json.h"
#include "io/scene/scene_component_types.h"
#include "io/scene/scene_serializer.h"
#include "search.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_registry.h"

namespace Vkm::Engine::SceneTools {

namespace {

struct ComponentRow {
    std::string_view name;
    bool (*isOn)(const Scene& scene, EntityId id);
};

#define VKM_COMPONENT_ROW(type, name) {name, [](const Scene& scene, EntityId id) { return scene.has<type>(id); }},
constexpr ComponentRow COMPONENTS[] = {VKM_COMPONENT_ROW(Hierarchy, "Hierarchy") VKM_SCENE_COMPONENTS(VKM_COMPONENT_ROW)};
#undef VKM_COMPONENT_ROW

// The behaviors stand for the component that holds them.
std::vector<std::string_view> partsOf(const Scene& scene, EntityId id) {
    std::vector<std::string_view> parts;
    for (const ComponentRow& row : COMPONENTS) {
        if (row.isOn(scene, id)) parts.push_back(row.name);
    }
    if (const ScriptComponent* script = scene.tryGet<ScriptComponent>(id)) {
        for (const auto& behavior : script->behaviors) parts.push_back(behavior->typeName());
        for (const UnknownBehavior& behavior : script->unknown) parts.push_back(behavior.type);
    }
    return parts;
}

EntityId entityAt(const Scene& scene, uint32_t number) {
    const EntityId id = scene.liveAt(number);
    if (!id) throw AgentRefusal("no entity has the number " + std::to_string(number) + "; 'find' lists those that there are");
    return id;
}

void refuseUnknownPart(const std::string& name) {
    const auto called = [&name](const ComponentRow& row) { return row.name == name; };
    if (std::any_of(std::begin(COMPONENTS), std::end(COMPONENTS), called) || BehaviorRegistry::contains(name)) return;
    std::string known;
    for (const ComponentRow& row : COMPONENTS) known += (known.empty() ? "" : ", ") + std::string(row.name);
    throw AgentRefusal("no component or behavior is called '" + name + "'. The components are: " + known + ". 'project' lists the behaviors.");
}

// Worked out now, because an earlier call may have moved it in this frame.
glm::vec3 placeOf(const Scene& scene, EntityId id) {
    return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, id)[3]);
}

bool fits(const Scene& scene, EntityId id, const FindArguments& given) {
    if (given.name && !matchesFilter(entityName(scene, id).buf, *given.name)) return false;
    if (given.under && !HierarchyOperations::isAncestorOf(scene, scene.liveAt(*given.under), id)) return false;
    if (given.component) {
        const std::vector<std::string_view> parts = partsOf(scene, id);
        if (std::find(parts.begin(), parts.end(), *given.component) == parts.end()) return false;
    }
    return !given.place || (scene.has<Transform>(id) && glm::distance(placeOf(scene, id), *given.place) <= *given.within);
}

std::string lineOf(const Scene& scene, EntityId id) {
    std::string line = std::to_string(id.slot()) + " " + entityName(scene, id).buf;
    std::string parts;
    for (const std::string_view part : partsOf(scene, id)) {
        // The line shows what is in these.
        if (part == "Hierarchy" || part == "Name" || part == "Transform" || part == "Script") continue;
        parts += (parts.empty() ? "" : ", ") + std::string(part);
    }
    if (!parts.empty()) line += " (" + parts + ")";
    if (scene.has<Transform>(id)) {
        const glm::vec3 place = placeOf(scene, id);
        char text[96];
        std::snprintf(text, sizeof(text), " at %.2f %.2f %.2f", place.x, place.y, place.z);
        line += text;
    }
    if (const EntityId parent = HierarchyOperations::parentOf(scene, id)) line += ", in " + std::to_string(parent.slot());
    if (const PrefabInstance* instance = scene.tryGet<PrefabInstance>(id)) line += ", prefab " + instance->source;
    return line + "\n";
}

} // namespace

std::string find(AgentCall& call, const FindArguments& given) {
    const Scene& scene = call.ec.world();
    if (given.place.has_value() != given.within.has_value()) throw AgentRefusal("'place' and 'within' go together");
    if (given.component) refuseUnknownPart(*given.component);
    if (given.under) entityAt(scene, *given.under);

    std::string lines;
    size_t count = 0;
    scene.forEachEntity([&](EntityId id) {
        if (!fits(scene, id, given)) return;
        lines += lineOf(scene, id);
        ++count;
    });
    return std::to_string(count) + " of " + std::to_string(scene.entityCount()) + " entities:\n" + lines;
}

std::string read(AgentCall& call, const ReadArguments& given) {
    const Scene& scene = call.ec.world();
    if (given.components) {
        for (const std::string& name : *given.components) refuseUnknownPart(name);
    }
    auto numberOf = [&scene](EntityId id) { return scene.isAlive(id) ? id.slot() : 0u; };
    const EntityNamer namer(numberOf);
    std::string out;
    for (const uint32_t number : given.entities) {
        const EntityId id = entityAt(scene, number);
        nlohmann::json components = nlohmann::json::object();
        SceneSerializer::saveComponents(scene, id, components, {call.ec.frame.resources, namer});
        // An entity is its plain number to an agent, in a behavior too.
        replaceEntities(components, [](uint32_t slot) { return slot; });
        if (given.components) {
            // A behavior goes by its own name, as `edit` takes it.
            const nlohmann::json script = components.value("Script", nlohmann::json::object());
            for (const nlohmann::json& one : script.value("behaviors", nlohmann::json::array())) components.emplace(one.at("type"), one.at("properties"));
            nlohmann::json chosen = nlohmann::json::object();
            for (const std::string& name : *given.components) {
                if (components.contains(name)) chosen[name] = std::move(components[name]);
            }
            components = std::move(chosen);
        }
        nlohmann::json entity = {{"id", number}, {"components", std::move(components)}};
        tidyNumbers(entity, "Entity");
        out += entity.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
    }
    return out;
}

} // namespace Vkm::Engine::SceneTools
