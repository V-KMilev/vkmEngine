#pragma once

#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "ecs/entity.h"
#include "resource/asset_type.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;
struct ScriptComponent;

namespace ComponentSerializer {

    /**
     * @brief The assets that a set of components refers to, with one list for each kind.
     *
     * Each list is named like the directory of its kind (VKM_ASSET_KINDS).
     */
    struct AssetRefs {
#define VKM_ASSET_REF_LIST(tag, Asset, name, dir, cooked) std::vector<Handle<Asset>> dir;
        VKM_ASSET_KINDS(VKM_ASSET_REF_LIST)
#undef VKM_ASSET_REF_LIST

#define VKM_ASSET_REF_LIST_OF(tag, Asset, name, dir, cooked) \
        static std::vector<Handle<Asset>>& of(AssetRefs& refs, Handle<Asset>) { return refs.dir; }
        VKM_ASSET_KINDS(VKM_ASSET_REF_LIST_OF)
#undef VKM_ASSET_REF_LIST_OF
    };

} // namespace ComponentSerializer

namespace SceneAssets {

    /**
     * @brief All the asset references of a set of entities.
     *
     * `names` has those of behaviors, and of references that nothing served (AssetRef::missingName).
     *
     * What an asset itself refers to, such as a material's textures, is not included.
     */
    struct EntityAssetRefs {
        ComponentSerializer::AssetRefs                 handles;
        std::vector<std::pair<AssetType, std::string>> names;
    };

    /**
     * @brief Add every asset reference of an entity to @p refs.
     *
     * @param scene     The scene that holds the entity.
     * @param id        Must be alive.
     * @param resources The graph that the entity's handles belong to.
     * @param refs      Receives the references. One that is found twice is added twice.
     */
    void collectAssetRefs(
        const Scene& scene,
        EntityId id,
        const ResourceManager& resources,
        EntityAssetRefs& refs
    );

    /**
     * @brief List the names that an entity keeps for assets that nothing served (AssetRef::missingName).
     *
     * @param scene The scene that holds the entity.
     * @param id    The entity.
     * @return The component's key and the name of each, in the order of the scene format.
     */
    std::vector<std::pair<const char*, std::string>> missingNamesOf(const Scene& scene, EntityId id);

    /**
     * @brief Add the kind and the name of every asset that the behaviors' fields name.
     *
     * Defined by the script system (system/script/scene_script.cpp).
     *
     * @param script    The behaviors of an entity.
     * @param resources The graph. In a behavior whose type is not registered, every string that names one of its assets counts.
     * @param names     Receives the kinds and the names.
     */
    void collectBehaviorAssetRefs(
        const ScriptComponent& script,
        const ResourceManager& resources,
        std::vector<std::pair<AssetType, std::string>>& names
    );

    /**
     * @brief Call @p visit for the path of each prefab that the behaviors' fields name (PrefabRef).
     *
     * Defined by the script system (system/script/scene_script.cpp).
     *
     * @param script The behaviors of an entity. One whose type is not registered has no fields to visit.
     * @param visit  Changes the path to set the field, also behind a const component, which holds its behaviors by pointer.
     */
    void forEachPrefabRef(const ScriptComponent& script, const std::function<void(std::string&)>& visit);

    /**
     * @brief Call @p visit for each material that some entities are drawn with, those of their terrains included.
     *
     * @param refs      As collectAssetRefs() found them.
     * @param resources The graph of the references.
     * @param visit     A material that is used twice is visited twice.
     */
    void forEachMaterialOf(
        const EntityAssetRefs& refs,
        const ResourceManager& resources,
        const std::function<void(MaterialHandle)>& visit
    );

} // namespace SceneAssets

namespace ComponentSerializer {

    // Defined in rows/component_rows.h, and instantiated for each component by the file of its folder in rows/.

    /// Add the asset references of the entity's @p T to @p refs, when it has one.
    template <typename T>
    void addAssetRefs(const Scene& scene, EntityId id, SceneAssets::EntityAssetRefs& refs);

    /// Add, under @p key, each name that the entity's @p T keeps for an asset that nothing served (AssetRef::missingName).
    template <typename T>
    void addMissingNames(
        const Scene& scene,
        EntityId id,
        const char* key,
        std::vector<std::pair<const char*, std::string>>& out
    );

} // namespace ComponentSerializer

} // namespace Vkm::Engine
