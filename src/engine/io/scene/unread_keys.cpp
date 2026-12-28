#define VKM_LOG_CATEGORY "IO"

#include "io/scene/unread_keys.h"

#include <algorithm>
#include <map>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "ecs/component/scene/hierarchy.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "io/json/reflect_json.h"
#include "io/scene/component_serializer.h"
#include "io/scene/scene_components.h"

namespace Vkm::Engine::SceneSerializer {

namespace {

using nlohmann::json;

const std::map<std::string, json>& componentShapes() {
    static const std::map<std::string, json> shapes = [] {
        std::map<std::string, json> out;
#define VKM_SCENE_SHAPE(Type, Key) out[Key] = ComponentSerializer::shape<Type>();
        VKM_SCENE_COMPONENTS(VKM_SCENE_SHAPE)
#undef VKM_SCENE_SHAPE
        out[sceneKey<Hierarchy>()] = ComponentSerializer::save(Hierarchy{});
        return out;
    }();
    return shapes;
}

} // namespace

const json* componentShape(const std::string& component) {
    const std::map<std::string, json>& shapes = componentShapes();
    const auto shape = shapes.find(component);
    return shape == shapes.end() ? nullptr : &shape->second;
}

void collectUnread(const json& components, uint32_t entity, UnreadKeys& unread) {
    if (!components.is_object()) return;
    ReflectJson::UnknownNames names;
    for (const auto& [key, block] : components.items()) {
        const json* shape = componentShape(key);
        if (!shape) unread.components.insert(key);
        else        ReflectJson::unreadKeys(block, *shape, key, unread.fields, &names);
    }
    // A default ScriptComponent does not show the fields of a behavior.
    const auto script = components.find(sceneKey<ScriptComponent>());
    if (script != components.end()) ComponentSerializer::unreadBehaviors(*script, unread.behaviors, unread.fields, names);
    for (const auto& name : names) unread.names.emplace(name, entity);
}

template<typename Settings>
void collectUnreadSettings(const json& block, const char* name, UnreadKeys& unread) {
    ReflectJson::unreadKeys(block, ReflectJson::shapeOf<Settings>(ReflectJson::PlainData{}), name, unread.fields);
}

template void collectUnreadSettings<Environment>(const json&, const char*, UnreadKeys&);
template void collectUnreadSettings<PhysicsSettings>(const json&, const char*, UnreadKeys&);

void collectUnreadBlocks(const json& doc, std::initializer_list<const char*> layout, UnreadKeys& unread) {
    if (!doc.is_object()) return;
    for (const auto& item : doc.items()) {
        // In C++17 a lambda cannot capture a structured binding.
        const std::string& key = item.key();
        const auto named = [&key](const char* has) { return key == has; };
        if (std::none_of(layout.begin(), layout.end(), named)) unread.blocks.insert(key);
    }
}

void warnUnread(const UnreadKeys& unread, const char* source) {
    for (const std::string& key : unread.blocks) {
        LOG_WARNING("Unknown key '%s' in '%s' (schema drift; dropped)", key.c_str(), source);
    }
    for (const std::string& key : unread.components) {
        LOG_WARNING("Unknown component key '%s' in '%s' (schema drift; dropped)", key.c_str(), source);
    }
    for (const std::string& type : unread.behaviors) {
        LOG_ERROR("'%s' names the behavior '%s', which the game's module does not have: check the name, and that one of the module's .cpp files includes the behavior's header", source, type.c_str());
    }
    for (const std::string& field : unread.fields) {
        LOG_WARNING("Unknown field '%s' in '%s' (schema drift; dropped)", field.c_str(), source);
    }
    for (const auto& [unknown, entity] : unread.names) {
        const auto& [field, name] = unknown;
        LOG_WARNING("Unknown value '%s' of '%s' in '%s', first on entity %u (schema drift; read as the default)", name.c_str(), field.c_str(), source, entity);
    }
}

} // namespace Vkm::Engine::SceneSerializer
