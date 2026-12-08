#include "io/scene/asset_refs.h"

#include <type_traits>

#include "ecs/references.h"
#include "ecs/scene.h"
#include "io/scene/scene_components.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::SceneAssets {

void collectAssetRefs(
    const Scene& scene,
    EntityId id,
    const ResourceManager& resources,
    EntityAssetRefs& refs
) {
    const auto emit = [&](const auto& ref) {
        using Asset = typename std::decay_t<decltype(ref)>::Asset;
        if (ref) ComponentSerializer::AssetRefs::of(refs.handles, Handle<Asset>(ref)).push_back(ref);
        else if (!ref.missingName.empty()) refs.names.emplace_back(ASSET_TYPE<Asset>, ref.missingName.str());
    };
#define VKM_SCENE_EMIT(Type, Key)                                                                      \
    if constexpr (NAMES_ASSETS<Type>) {                                                                \
        if (const Type* held = scene.tryGet<Type>(id)) References::forEach<IsAssetRef>(*held, emit);   \
    }
    VKM_SCENE_COMPONENTS(VKM_SCENE_EMIT)
#undef VKM_SCENE_EMIT

    if (const ScriptComponent* script = scene.tryGet<ScriptComponent>(id)) {
        collectBehaviorAssetRefs(*script, resources, refs.names);
    }
}

std::vector<std::pair<const char*, std::string>> missingNamesOf(const Scene& scene, EntityId id) {
    std::vector<std::pair<const char*, std::string>> out;
    const char* key = nullptr;
    const auto keep = [&](const auto& ref) {
        if (!ref && !ref.missingName.empty()) out.emplace_back(key, ref.missingName.str());
    };
#define VKM_SCENE_MISSING(Type, Key)                                    \
    if constexpr (NAMES_ASSETS<Type>) {                                 \
        key = Key;                                                      \
        if (const Type* held = scene.tryGet<Type>(id)) References::forEach<IsAssetRef>(*held, keep); \
    }
    VKM_SCENE_COMPONENTS(VKM_SCENE_MISSING)
#undef VKM_SCENE_MISSING
    return out;
}

void forEachMaterialOf(
    const EntityAssetRefs& refs,
    const ResourceManager& resources,
    const std::function<void(MaterialHandle)>& visit
) {
    for (const MaterialHandle& material : refs.handles.materials) visit(material);
    for (const auto& [type, name] : refs.names) {
        if (type != AssetType::Material) continue;
        if (const MaterialHandle named = resources.findByName<MaterialAsset>(name)) visit(named);
    }
    for (const TerrainHandle& terrain : refs.handles.terrains) {
        const TerrainAsset* held = resources.tryGet(terrain);
        if (held) held->forEachReference(visit, [](MeshHandle) {});
    }
}

} // namespace Vkm::Engine::SceneAssets
