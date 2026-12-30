#include "agent/agent_components.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include <nlohmann/json.hpp>

#include "actions/component_actions.h"
#include "agent/agent_tools.h"
#include "base/reflect/reflect.h"
#include "core/frame_context.h"
#include "ecs/component/scene/hierarchy.h"
#include "ecs/scene.h"
#include "io/asset/asset_loader.h"
#include "io/scene/component_serializer.h"
#include "io/scene/entity_mapping.h"
#include "io/scene/scene_component_types.h"

namespace Vkm::Engine {

namespace {

template<typename T>
void setComponent(EditorCoreContext& ec, EntityId id, const nlohmann::json& fields, const char* label) {
    const Scene& scene = ec.world();
    const T* live = scene.tryGet<T>(id);
    const T was = live ? *live : T{};
    T value = was;
    auto bySlot = [&scene](uint32_t number) { return scene.liveAt(number); };
    const EntityResolver entities(bySlot);
    ComponentSerializer::load(fields, value, {Loader(ec.frame.resources), entities});
    settleRanges(ec, value, was, sceneKey<T>());
    if (!live) EditorActions::addComponent(ec, {id}, value, sceneKey<T>(), label);
    else if (!Reflect::same(*live, value)) ec.state.document.commands.push(EditorActions::giveValues(ec, id, value, label));
}

template<typename T>
AgentComponent rowOf(const char* name) {
    // A ragdoll owns other entities, which only its own actions make and delete.
    constexpr bool BY_OTHER_MEANS = std::is_same_v<T, Hierarchy> || std::is_same_v<T, ScriptComponent> || std::is_same_v<T, Ragdoll>;
    constexpr bool STAYS          = std::is_same_v<T, Name> || std::is_same_v<T, Transform>;
    AgentComponent row{name, [](const Scene& scene, EntityId id) { return scene.has<T>(id); }, nullptr, nullptr};
    if constexpr (!BY_OTHER_MEANS) {
        row.set = &setComponent<T>;
        if constexpr (!STAYS) {
            row.remove = [](EditorCoreContext& ec, EntityId id, const char* label) {
                EditorActions::removeComponent<T>(ec, {id}, sceneKey<T>(), label);
            };
        }
    }
    return row;
}

} // namespace

const std::vector<AgentComponent>& agentComponents() {
#define VKM_AGENT_COMPONENT(Type, Key) rowOf<Type>(Key),
    static const std::vector<AgentComponent> s_rows = {
        rowOf<Hierarchy>(sceneKey<Hierarchy>()),
        VKM_SCENE_COMPONENTS(VKM_AGENT_COMPONENT)
    };
#undef VKM_AGENT_COMPONENT
    return s_rows;
}

const AgentComponent* agentComponent(const std::string& name) {
    const std::vector<AgentComponent>& rows = agentComponents();
    const auto row = std::find_if(rows.begin(), rows.end(), [&name](const AgentComponent& one) { return one.name == name; });
    return row != rows.end() ? &*row : nullptr;
}

EntityId entityNumbered(const Scene& scene, uint32_t number) {
    const EntityId id = scene.liveAt(number);
    if (!id) throw AgentRefusal("no entity has the number " + std::to_string(number) + "; 'find' lists those that there are");
    return id;
}

} // namespace Vkm::Engine
