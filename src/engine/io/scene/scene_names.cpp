#define VKM_LOG_CATEGORY "IO"

#include "io/scene/scene_names.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <optional>
#include <set>
#include <system_error>
#include <utility>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "ecs/component/script/script_component.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/component_serializer.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_components.h"
#include "io/scene/scene_file.h"

namespace Vkm::Engine::SceneSerializer {

namespace {

using nlohmann::json;

template<typename Visit>
void forEachString(const json& node, const Visit& visit) {
    if (node.is_object() || node.is_array()) {
        for (const json& item : node) forEachString(item, visit);
    } else if (node.is_string()) {
        visit(node.get_ref<const std::string&>());
    }
}

void addIfAsset(const std::string& name, AssetNames& names) {
    const std::optional<AssetType> kind = AssetName::kindOf(name);
    const AssetFolder& folder = AssetFolder::project();
    std::error_code ec;
    if (kind && (
        folder.contains(name) || std::filesystem::exists(folder.resolve(AssetName::fileOf(name)), ec)
    )) {
        names.emplace_back(*kind, name);
    }
}

// By its folder, because a behavior names a scene by the same extension.
bool isPrefab(const std::string& name) {
    if (std::filesystem::path(name).extension() != SCENE_EXTENSION) return false;
    const std::filesystem::path file = Roots::resolveProjectPath(name);
    std::error_code ec;
    return std::filesystem::exists(file, ec) && !Roots::below(file, Roots::prefabs()).empty();
}

struct Named {
    AssetNames            assets;
    std::set<std::string> prefabs;  ///< Each is read once, so that prefabs that name each other end.
};

// A component of the wrong shape names nothing here. Its load says what is wrong with it.
template<typename T>
void addNamesOf(const json& components, const char* key, AssetNames& names) {
    const auto block = components.find(key);
    if (block == components.end()) return;
    try {
        ComponentSerializer::assetNames<T>(*block, names);
    } catch (const std::exception& e) {
        LOG_DEBUG("%s names nothing before its load, which says why: %s", key, e.what());
    }
}

void namesInPrefab(const std::string& path, Named& named);

void namesIn(const json& components, Named& named) {
    if (!components.is_object()) return;
#define VKM_SCENE_NAMES(Type, Key) addNamesOf<Type>(components, Key, named.assets);
    VKM_SCENE_COMPONENTS(VKM_SCENE_NAMES)
#undef VKM_SCENE_NAMES
    const auto script = components.find(sceneKey<ScriptComponent>());
    if (script == components.end()) return;
    forEachString(*script, [&](const std::string& text) {
        addIfAsset(text, named.assets);
        if (isPrefab(text)) namesInPrefab(text, named);
    });
}

void namesInPrefab(const std::string& path, Named& named) {
    if (!named.prefabs.insert(path).second) return;
    const std::shared_ptr<const json> file = Prefab::document(path);
    if (!file) return;
    for (const json& part : file->at("entities")) {
        if (const auto components = part.find("components"); components != part.end()) {
            namesIn(*components, named);
        }
    }
}

} // namespace

AssetNames assetNames(const json& doc) {
    const auto entries = doc.find("entities");
    if (!doc.is_object() || entries == doc.end() || !entries->is_array()) return {};
    Named named;
    for (const json& entry : *entries) {
        if (!entry.is_object()) continue;
        if (const auto components = entry.find("components"); components != entry.end()) {
            namesIn(*components, named);
        }
        const auto prefab = entry.find("prefab");
        if (prefab == entry.end() || !prefab->is_string()) continue;
        namesInPrefab(prefab->get<std::string>(), named);
        // An override has the value of one field, so a block of overrides reads like a component.
        const auto overrides = entry.find("overrides");
        if (overrides == entry.end() || !overrides->is_object()) continue;
        for (const auto& [uid, components] : overrides->items()) namesIn(components, named);
    }
    std::sort(named.assets.begin(), named.assets.end());
    named.assets.erase(std::unique(named.assets.begin(), named.assets.end()), named.assets.end());
    return std::move(named.assets);
}

AssetNames unknownBehaviorNames(const ScriptComponent& script) {
    AssetNames names;
    for (const UnknownBehavior& unknown : script.unknown) {
        try {
            forEachString(parseJson(unknown.properties.text), [&](const std::string& text) { addIfAsset(text, names); });
        } catch (const json::parse_error& e) {
            LOG_ERROR("Behavior '%s', kept as text, holds no JSON: %s", unknown.type.c_str(), e.what());
        }
    }
    return names;
}

std::vector<std::string> prefabsOf(const json& doc) {
    std::set<std::string> prefabs;
    const auto entries = doc.find("entities");
    if (!doc.is_object() || entries == doc.end() || !entries->is_array()) return {};
    for (const json& entry : *entries) {
        if (!entry.is_object()) continue;
        const auto prefab = entry.find("prefab");
        if (prefab == entry.end() || !prefab->is_string()) continue;
        prefabs.insert(prefab->get<std::string>());
    }
    return std::vector<std::string>(prefabs.begin(), prefabs.end());
}

} // namespace Vkm::Engine::SceneSerializer
