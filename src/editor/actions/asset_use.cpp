#include "actions/asset_use.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <vector>

#include "ecs/component/animation/animator.h"
#include "ecs/scene.h"
#include "io/asset/material_file.h"
#include "resource/asset/animation_clip_asset.h"
#include "resource/asset/audio_clip_asset.h"
#include "resource/asset/font_asset.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/skeleton_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine::AssetUse {

namespace {

using EntityRefs = SceneAssets::EntityAssetRefs;
using AssetRefs  = ComponentSerializer::AssetRefs;

template<typename Asset>
void markByName(const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    for (const auto& [type, name] : refs.names) {
        if (type != ASSET_TYPE<Asset>) continue;
        if (const Handle<Asset> h = resources.findByName<Asset>(name)) used.mark(h.id());
    }
}

template<auto List>
void markKindNamed(const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    using Asset = typename std::decay_t<decltype(refs.handles.*List)>::value_type::Asset;
    for (const Handle<Asset>& h : refs.handles.*List) used.mark(h.id());
    markByName<Asset>(refs, resources, used);
}

void materialsNamed(const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    const auto mark = [&](MaterialHandle material) { used.mark(material.id()); };
    SceneAssets::forEachMaterialOf(refs, resources, mark);
}

void materialsInUse(const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    materialsNamed(refs, resources, used);
    const auto mark = [&](MaterialHandle material) { used.mark(material.id()); };
    // Also a terrain that no entity uses names its materials.
    resources.forEachOfType<TerrainAsset>([&](TerrainHandle, const TerrainAsset& terrain) {
        terrain.forEachReference(mark, [](MeshHandle) {});
    });
}

void meshesInUse(const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    markKindNamed<&AssetRefs::meshes>(refs, resources, used);
    const auto mark = [&](MeshHandle mesh) { used.mark(mesh.id()); };
    resources.forEachOfType<TerrainAsset>([&](TerrainHandle, const TerrainAsset& terrain) {
        terrain.forEachReference([](MaterialHandle) {}, mark);
    });
}

// A file read for two uses is two textures of one name, in use while either is.
void markOtherReads(const ResourceManager& resources, UsedSlots& used) {
    std::unordered_set<std::string_view> files;
    resources.forEachOfType<TextureAsset>([&](TextureHandle h, const TextureAsset& texture) {
        if (used.has(h.id())) files.insert(texture.name());
    });
    resources.forEachOfType<TextureAsset>([&](TextureHandle h, const TextureAsset& texture) {
        if (files.count(texture.name())) used.mark(h.id());
    });
}

void texturesInUse(const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    markKindNamed<&AssetRefs::textures>(refs, resources, used);
    // Also a material that no entity uses names its textures.
    resources.forEachOfType<MaterialAsset>([&](MaterialHandle, const MaterialAsset& m) {
        for (const TexField& f : MATERIAL_TEXTURE_FIELDS) {
            if (m.*f.member) used.mark((m.*f.member).id());
        }
    });
    markOtherReads(resources, used);
}

void skeletonsInUse(const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    markKindNamed<&AssetRefs::skeletons>(refs, resources, used);
    // A mesh and a clip name their skeleton with a string.
    const auto claimByName = [&](const std::string& name) {
        if (const SkeletonHandle rig = resources.findByName<SkeletonAsset>(name)) {
            used.mark(rig.id());
        }
    };
    resources.forEachOfType<MeshAsset>([&](MeshHandle, const MeshAsset& m) {
        if (!m.skin.empty()) claimByName(m.skeleton);
    });
    resources.forEachOfType<AnimationClipAsset>([&](AnimationClipHandle, const AnimationClipAsset& c) {
        claimByName(c.skeleton);
    });
}

void clipsInUse(
    const EntityRefs& refs,
    const Scene& scene,
    const ResourceManager& resources,
    UsedSlots& used
) {
    markKindNamed<&AssetRefs::clips>(refs, resources, used);
    // The clip that a crossfade is leaving is not saved, but it is still sampled.
    scene.forEach<Animator>([&](EntityId, const Animator& a) {
        if (a.fadeFrom) used.mark(a.fadeFrom.id());
    });
}

} // namespace

void markNamed(AssetType type, const EntityRefs& refs, const ResourceManager& resources, UsedSlots& used) {
    switch (type) {
        case AssetType::Material:      materialsNamed(refs, resources, used); break;
        case AssetType::Texture:       markKindNamed<&AssetRefs::textures>(refs, resources, used); break;
        case AssetType::Mesh:          markKindNamed<&AssetRefs::meshes>(refs, resources, used); break;
        case AssetType::Skeleton:      markKindNamed<&AssetRefs::skeletons>(refs, resources, used); break;
        case AssetType::AnimationClip: markKindNamed<&AssetRefs::clips>(refs, resources, used); break;
        case AssetType::AudioClip:     markKindNamed<&AssetRefs::sounds>(refs, resources, used); break;
        case AssetType::Terrain:       markKindNamed<&AssetRefs::terrains>(refs, resources, used); break;
        case AssetType::Font:          markKindNamed<&AssetRefs::fonts>(refs, resources, used); break;
        case AssetType::Count:         break;
    }
}

void markUsed(
    AssetType type,
    const EntityRefs& refs,
    const Scene& scene,
    const ResourceManager& resources,
    UsedSlots& used
) {
    switch (type) {
        case AssetType::Material:      materialsInUse(refs, resources, used); break;
        case AssetType::Texture:       texturesInUse(refs, resources, used); break;
        case AssetType::Mesh:          meshesInUse(refs, resources, used); break;
        case AssetType::Skeleton:      skeletonsInUse(refs, resources, used); break;
        case AssetType::AnimationClip: clipsInUse(refs, scene, resources, used); break;
        case AssetType::AudioClip:
        case AssetType::Terrain:
        case AssetType::Font:
        case AssetType::Count:         markNamed(type, refs, resources, used); break;
    }
}

bool isUsed(AssetType type, StorageIndex key, const Scene& scene, const ResourceManager& resources) {
    EntityRefs refs;
    scene.forEachEntity([&](EntityId id) { SceneAssets::collectAssetRefs(scene, id, resources, refs); });
    std::vector<uint8_t> marks;
    UsedSlots used{marks};
    markUsed(type, refs, scene, resources, used);
    return used.has(key.index);
}

std::vector<EntityId> usersOf(
    AssetType type,
    StorageIndex key,
    const Scene& scene,
    const ResourceManager& resources
) {
    std::vector<uint8_t> file;
    UsedSlots asked{file};
    asked.mark(key.index);
    if (type == AssetType::Texture) markOtherReads(resources, asked);

    std::vector<uint8_t>  marks;
    std::vector<uint32_t> slots;
    std::vector<EntityId> users;
    scene.forEachEntity([&](EntityId id) {
        EntityRefs refs;
        SceneAssets::collectAssetRefs(scene, id, resources, refs);
        std::fill(marks.begin(), marks.end(), uint8_t{0});
        slots.clear();
        UsedSlots named{marks, &slots};
        markNamed(type, refs, resources, named);
        const auto isAsked = [&](uint32_t slot) { return asked.has(slot); };
        if (std::any_of(slots.begin(), slots.end(), isAsked)) users.push_back(id);
    });
    return users;
}

} // namespace Vkm::Engine::AssetUse
