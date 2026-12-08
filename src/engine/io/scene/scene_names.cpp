#define VKM_LOG_CATEGORY "IO"

#include "io/scene/scene_names.h"

#include <algorithm>
#include <exception>
#include <filesystem>
#include <optional>
#include <set>
#include <system_error>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "ecs/references.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/scene/component_serializer.h"
#include "io/scene/prefab.h"
#include "io/scene/scene_components.h"

namespace Vkm::Engine::SceneSerializer {

namespace {

using nlohmann::json;

void projectAssetsNamedIn(const json& node, AssetNames& names) {
    if (node.is_object() || node.is_array()) {
        for (const json& item : node) projectAssetsNamedIn(item, names);
        return;
    }
    if (!node.is_string()) return;
    const std::string& name = node.get_ref<const std::string&>();
    const std::optional<AssetType> kind = AssetName::kindOf(name);
    const AssetFolder& folder = AssetFolder::project();
    std::error_code ec;
    if (kind && (
        folder.contains(name) || std::filesystem::exists(folder.resolve(AssetName::fileOf(name)), ec)
    )) {
        names.emplace_back(*kind, name);
    }
}

// A component of the wrong shape names nothing here. Its load says what is wrong with it.
void namesIn(const json& components, AssetNames& names) {
    if (!components.is_object()) return;
#define VKM_SCENE_NAMES(Type, Key)                                                                \
    if constexpr (NAMES_ASSETS<Type>) {                                                           \
        if (const auto block = components.find(Key); block != components.end()) {                 \
            try {                                                                                 \
                ComponentSerializer::assetNames<Type>(*block, names);                             \
            } catch (const std::exception& e) {                                                   \
                LOG_DEBUG("%s names nothing before its load, which says why: %s", Key, e.what()); \
            }                                                                                     \
        }                                                                                         \
    }
    VKM_SCENE_COMPONENTS(VKM_SCENE_NAMES)
#undef VKM_SCENE_NAMES
    if (const auto script = components.find(sceneKey<ScriptComponent>()); script != components.end()) {
        projectAssetsNamedIn(*script, names);
    }
}

} // namespace

AssetNames assetNames(const json& doc) {
    AssetNames names;
    const auto entries = doc.find("entities");
    if (!doc.is_object() || entries == doc.end() || !entries->is_array()) return names;
    for (const json& entry : *entries) {
        if (!entry.is_object()) continue;
        if (const auto components = entry.find("components"); components != entry.end()) {
            namesIn(*components, names);
        }
        const auto prefab = entry.find("prefab");
        if (prefab == entry.end() || !prefab->is_string()) continue;
        if (const std::shared_ptr<const json> file = Prefab::document(prefab->get<std::string>())) {
            for (const json& part : file->at("entities")) {
                if (const auto components = part.find("components"); components != part.end()) {
                    namesIn(*components, names);
                }
            }
        }
        // An override has the value of one field, so a block of overrides reads like a component.
        const auto overrides = entry.find("overrides");
        if (overrides == entry.end() || !overrides->is_object()) continue;
        for (const auto& [uid, components] : overrides->items()) namesIn(components, names);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

AssetNames unknownBehaviorNames(const ScriptComponent& script) {
    AssetNames names;
    for (const UnknownBehavior& unknown : script.unknown) {
        projectAssetsNamedIn(json::parse(unknown.properties, nullptr, false), names);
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
