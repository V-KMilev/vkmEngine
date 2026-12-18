#define VKM_LOG_CATEGORY "IO"

#include "io/scene/unread_keys.h"

#include <algorithm>
#include <map>
#include <string_view>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "base/reflect/reflect.h"
#include "ecs/settings/environment.h"
#include "ecs/settings/physics_settings.h"
#include "io/json/reflect_json.h"
#include "io/scene/component_serializer.h"
#include "io/scene/scene_components.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::SceneSerializer {

namespace {

using nlohmann::json;

// One element in each empty list, so that a save writes every key that can exist.
template<typename T>
void growLists(T& value) {
    if constexpr (Reflect::IsVector<T>::value) {
        if (value.empty()) value.emplace_back();
        growLists(value.front());
    } else if constexpr (Reflect::IS_REFLECTED<T>) {
        Reflect::forEachField(value, [](std::string_view, auto& field) { growLists(field); });
    }
}

template<typename T>
T shapeOf() {
    T value{};
    growLists(value);
    return value;
}

const std::map<std::string, json>& componentShapes() {
    static const std::map<std::string, json> shapes = [] {
        // Never used, because default values refer to nothing.
        const ResourceManager noAssets;
        auto noEntity = [](EntityId) { return 0u; };
        const EntityNamer name(noEntity);

        const ComponentSerializer::Namer namer{noAssets, name};
        std::map<std::string, json> out;
#define VKM_SCENE_SHAPE(Type, Key) out[Key] = ComponentSerializer::save(shapeOf<Type>(), namer);
        VKM_SCENE_COMPONENTS(VKM_SCENE_SHAPE)
#undef VKM_SCENE_SHAPE
        out[sceneKey<Hierarchy>()] = ComponentSerializer::save(Hierarchy{});
        return out;
    }();
    return shapes;
}

} // namespace

void collectUnread(const json& components, UnreadKeys& unread) {
    if (!components.is_object()) return;
    const std::map<std::string, json>& shapes = componentShapes();
    for (const auto& [key, block] : components.items()) {
        const auto shape = shapes.find(key);
        if (shape == shapes.end()) unread.components.insert(key);
        else                       ReflectJson::unreadKeys(block, shape->second, key, unread.fields);
    }
    // A default ScriptComponent does not show the fields of a behavior.
    const auto script = components.find(sceneKey<ScriptComponent>());
    if (script != components.end()) ComponentSerializer::unreadBehaviorFields(*script, unread.fields);
}

template<typename Settings>
void collectUnreadSettings(const json& block, const char* name, UnreadKeys& unread) {
    ReflectJson::unreadKeys(block, ComponentSerializer::save(shapeOf<Settings>()), name, unread.fields);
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
    for (const std::string& field : unread.fields) {
        LOG_WARNING("Unknown field '%s' in '%s' (schema drift; dropped)", field.c_str(), source);
    }
}

} // namespace Vkm::Engine::SceneSerializer
