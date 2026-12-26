#define VKM_LOG_CATEGORY "EDITOR"

#include "engine_defaults.h"

#include <system_error>

#include <nlohmann/json.hpp>

#include "vkm_log/logger.h"

#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/json/json_file.h"
#include "io/project/roots.h"
#include "io/scene/scene_names.h"
#include "io/whole_file_write.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::EngineDefaults {

namespace {

bool copyIntoProject(const std::string& name) {
    return AssetFolder::project().copyFileFrom(AssetFolder::engine(), AssetName::fileOf(name));
}

// Copies each file that a prefab or a material of the engine's names.
bool copyNamedIn(const std::string& file) {
    nlohmann::json doc;
    if (!readJsonFile(AssetFolder::engine().resolve(file), doc, "Default asset")) return false;
    for (const nlohmann::json& value : doc.flatten()) {
        if (!value.is_string()) continue;
        const std::string name = value.get<std::string>();
        if (!AssetName::kindOf(name)) continue;
        if (lowercaseExtension(name) == MATERIAL_EXTENSION && !copyNamedIn(name)) return false;
        if (!copyIntoProject(name)) return false;
    }
    return true;
}

} // namespace

template<typename Asset>
Handle<Asset> load(const std::string& name, ResourceManager& resources) {
    if (const Handle<Asset> held = resources.findByName<Asset>(name)) return held;
    if (!copyIntoProject(name)) return {};
    return loadAsset<Asset>(name, Loader(resources).readingNow());
}

template MeshHandle load<MeshAsset>(const std::string&, ResourceManager&);
template MaterialHandle load<MaterialAsset>(const std::string&, ResourceManager&);

std::string effect(const std::string& file) {
    const std::filesystem::path source = AssetFolder::engine().resolve(file);
    const std::filesystem::path target = Roots::prefabs() / "effects" / source.filename();
    const std::string path = Roots::toProjectRelative(target.string());
    std::error_code ec;
    // The prefab is copied last, so what it names is there when it is.
    if (std::filesystem::exists(target, ec) || !copyNamedIn(file)) return path;
    if (const std::error_code refused = WholeFileWrite::copy(source, target)) {
        LOG_ERROR("Could not copy %s to %s: %s", source.string().c_str(), target.string().c_str(), refused.message().c_str());
    }
    return path;
}

std::filesystem::path scene() {
    const std::filesystem::path file = AssetFolder::engine().resolve(SCENE);
    nlohmann::json doc;
    if (!readJsonFile(file, doc, "Default scene")) return {};
    for (const auto& [kind, name] : SceneSerializer::assetNames(doc)) {
        if (!copyIntoProject(name)) return {};
    }
    return file;
}

} // namespace Vkm::Engine::EngineDefaults
