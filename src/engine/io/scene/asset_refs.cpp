#include "io/scene/asset_refs.h"

#include "ecs/component/script/script_component.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/scene.h"
#include "io/scene/scene_components.h"
#include "resource/resource_manager.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"

namespace Vkm::Engine::SceneAssets {

void collectAssetRefs(
    const Scene& scene,
    EntityId id,
    const ResourceManager& resources,
    EntityAssetRefs& refs
) {
#define VKM_SCENE_ADD(Type, Key) ComponentSerializer::addAssetRefs<Type>(scene, id, refs);
    VKM_SCENE_COMPONENTS(VKM_SCENE_ADD)
#undef VKM_SCENE_ADD

    const UIText* text = scene.tryGet<UIText>(id);
    if (text && !text->font.empty()) refs.names.emplace_back(AssetType::Font, text->font);
    if (const ScriptComponent* script = scene.tryGet<ScriptComponent>(id)) {
        collectBehaviorAssetRefs(*script, resources, refs.names);
    }
}

std::vector<std::pair<const char*, std::string>> missingNamesOf(const Scene& scene, EntityId id) {
    std::vector<std::pair<const char*, std::string>> out;
#define VKM_SCENE_MISSING(Type, Key) ComponentSerializer::addMissingNames<Type>(scene, id, Key, out);
    VKM_SCENE_COMPONENTS(VKM_SCENE_MISSING)
#undef VKM_SCENE_MISSING
    return out;
}

void forEachMaterialOf(
    const EntityAssetRefs& refs,
    const ResourceManager& resources,
    const std::function<void(MaterialHandle)>& visit
) {
    for (const auto& [type, key] : refs.handles) {
        if (type == AssetType::Material) visit(MaterialHandle{key});
        if (type != AssetType::Terrain) continue;
        const TerrainAsset* terrain = resources.tryGet(TerrainHandle{key});
        if (terrain) terrain->forEachReference(visit, [](MeshHandle) {});
    }
    for (const auto& [type, name] : refs.names) {
        if (type != AssetType::Material) continue;
        if (const MaterialHandle named = resources.findByName<MaterialAsset>(name)) visit(named);
    }
}

} // namespace Vkm::Engine::SceneAssets
