#include "engine_defaults.h"

#include <nlohmann/json.hpp>

#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "io/json/json_file.h"
#include "io/scene/scene_names.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::EngineDefaults {

namespace {

bool copyIntoProject(const std::string& name) {
    return AssetFolder::project().copyFileFrom(AssetFolder::engine(), AssetName::fileOf(name));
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
