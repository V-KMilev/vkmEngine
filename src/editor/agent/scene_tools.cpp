#include "agent/scene_tools.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "agent/agent_components.h"
#include "agent/agent_tools.h"
#include "base/math/aabb.h"
#include "base/math/rotation.h"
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
#include "io/scene/scene_serializer.h"
#include "search.h"
#include "session/play_session.h"
#include "system/script/behavior_base.h"
#include "system/script/behavior_registry.h"
#include "view/camera_controller_system.h"
#include "view/view_framing.h"

namespace Vkm::Engine::SceneTools {

namespace {

constexpr size_t MOST_LINES = LONGEST_ANSWER - 1024;  ///< In bytes, of entities in one answer. The rest is for the last line and for what stands before and after them.

// The behaviors stand for the component that holds them.
std::vector<std::string_view> partsOf(const Scene& scene, EntityId id) {
    std::vector<std::string_view> parts;
    for (const AgentComponent& component : agentComponents()) {
        if (component.isOn(scene, id)) parts.push_back(component.name);
    }
    if (const ScriptComponent* script = scene.tryGet<ScriptComponent>(id)) {
        for (const auto& behavior : script->behaviors) parts.push_back(behavior->typeName());
        for (const UnknownBehavior& behavior : script->unknown) parts.push_back(behavior.type);
    }
    return parts;
}

// Worked out now, because an earlier call may have moved it in this frame.
glm::vec3 placeOf(const Scene& scene, EntityId id) {
    return glm::vec3(HierarchyOperations::computeWorldMatrix(scene, id)[3]);
}

bool searches(const FindArguments& given) {
    return given.name || given.component || given.place;
}

bool fits(const Scene& scene, EntityId id, const FindArguments& given) {
    const EntityId under = given.under.value_or(0) != 0 ? scene.liveAt(*given.under) : EntityId{};
    if (!searches(given)) return HierarchyOperations::parentOf(scene, id) == under;
    if (under && !HierarchyOperations::isAncestorOf(scene, under, id)) return false;
    if (given.name && !matchesFilter(entityName(scene, id).buf, *given.name)) return false;
    if (given.component) {
        const std::vector<std::string_view> parts = partsOf(scene, id);
        if (std::find(parts.begin(), parts.end(), *given.component) == parts.end()) return false;
    }
    return !given.place || (scene.has<Transform>(id) && glm::distance(placeOf(scene, id), *given.place) <= *given.within);
}

} // namespace

std::string lineOf(const Scene& scene, const ResourceManager& resources, EntityId id) {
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
        const Math::AABB box  = ViewFraming::subtreeBox(scene, resources, id);
        const glm::vec3 size  = box.max - box.min;
        char text[96];
        std::snprintf(text, sizeof(text), " at %.2f %.2f %.2f", place.x, place.y, place.z);
        line += text;
        std::snprintf(text, sizeof(text), ", size %.2f %.2f %.2f", size.x, size.y, size.z);
        if (box.valid()) line += text;
    }
    if (const EntityId parent = HierarchyOperations::parentOf(scene, id)) line += ", in " + std::to_string(parent.slot());
    if (const size_t below = HierarchyOperations::collectSubtree(scene, id).size() - 1) line += ", " + std::to_string(below) + " below it";
    if (const PrefabInstance* instance = scene.tryGet<PrefabInstance>(id)) line += ", prefab " + instance->source;
    return line + "\n";
}

std::string viewWords(const EditorCoreContext& ec) {
    const Scene& scene = ec.world();
    glm::vec3 at{0.0f};
    glm::vec3 forward{0.0f};
    if (ec.play.isPlaying() && !ec.play.isEjected()) {
        const EntityId camera = ec.frame.camera.of(scene);
        if (!scene.has<Transform>(camera)) return "The game has no camera.\n";
        at      = placeOf(scene, camera);
        forward = Math::computeForward(Math::worldRotationOf(HierarchyOperations::computeWorldMatrix(scene, camera)));
    } else {
        const ViewAim aim = ec.cameraController.aim(scene);
        at      = aim.ray.origin;
        forward = aim.ray.direction;
    }
    char words[160];
    std::snprintf(
        words,
        sizeof(words),
        "The view is at %.2f %.2f %.2f and looks along %.2f %.2f %.2f.\n",
        at.x,
        at.y,
        at.z,
        forward.x,
        forward.y,
        forward.z
    );
    return words;
}

void refuseUnknownPart(const std::string& name) {
    if (agentComponent(name) || BehaviorRegistry::contains(name)) return;
    std::string known;
    for (const AgentComponent& component : agentComponents()) known += (known.empty() ? "" : ", ") + std::string(component.name);
    throw AgentRefusal("no component or behavior is called '" + name + "'. The components are: " + known + ". 'project' lists the behaviors.");
}

std::string find(AgentCall& call, const FindArguments& given) {
    const Scene& scene = call.ec.world();
    if (given.place.has_value() != given.within.has_value()) throw AgentRefusal("'place' and 'within' go together");
    if (given.component) refuseUnknownPart(*given.component);
    if (given.under.value_or(0) != 0) entityNumbered(scene, *given.under);

    std::vector<EntityId> found;
    scene.forEachEntity([&](EntityId id) {
        if (fits(scene, id, given)) found.push_back(id);
    });
    if (given.place) {
        const auto away = [&](EntityId id) { return glm::distance(placeOf(scene, id), *given.place); };
        std::stable_sort(found.begin(), found.end(), [&away](EntityId a, EntityId b) { return away(a) < away(b); });
    }
    // Each line looks at all that is below its entity, so none is made that does not fit.
    std::string lines;
    size_t shown = 0;
    while (shown < found.size() && lines.size() < MOST_LINES) lines += lineOf(scene, call.ec.frame.resources, found[shown++]);
    if (shown < found.size()) lines += "(" + std::to_string(found.size() - shown) + " more are left out: ask for fewer at once)\n";
    const std::string where = searches(given) ? "" : given.under.value_or(0) != 0 ? " right below it" : " at the top of the scene";
    return std::to_string(found.size()) + " of " + std::to_string(scene.entityCount()) + " entities" + where + ":\n" + lines;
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
        const EntityId id = entityNumbered(scene, number);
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
