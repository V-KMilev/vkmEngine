#pragma once

#include <cstdint>
#include <vector>

#include "base/container/storage_index.h"
#include "ecs/entity.h"
#include "io/scene/asset_refs.h"
#include "resource/asset_type.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;

/**
 * @brief Marks which assets of one kind are used, by slot.
 */
struct UsedSlots {
    std::vector<uint8_t>&  marks;
    std::vector<uint32_t>* first = nullptr;  ///< When given, takes each slot the first time it is marked.

    void mark(uint32_t slot) {
        if (slot >= marks.size()) marks.resize(slot + 1, 0);
        if (first && marks[slot] == 0) first->push_back(slot);
        marks[slot] = 1;
    }
    bool has(uint32_t slot) const { return slot < marks.size() && marks[slot] != 0; }
};

/**
 * @brief Finds what uses an asset.
 */
namespace AssetUse {

/**
 * @brief Mark each asset of @p type that @p refs name, by handle or by name.
 *
 * @param type      The kind to mark.
 * @param refs      What the entities name.
 * @param resources The assets.
 * @param used      Takes the marks.
 */
void markNamed(
    AssetType type,
    const SceneAssets::EntityAssetRefs& refs,
    const ResourceManager& resources,
    UsedSlots& used
);

/**
 * @brief Mark what markNamed() marks, and each asset of @p type that the sky or another asset uses.
 *
 * A texture is marked with every other read of its file.
 *
 * @param type      The kind to mark.
 * @param refs      What the entities name.
 * @param scene     Its Animators hold the clips that they fade from, and its sky names an image.
 * @param resources The assets.
 * @param used      Takes the marks.
 */
void markUsed(
    AssetType type,
    const SceneAssets::EntityAssetRefs& refs,
    const Scene& scene,
    const ResourceManager& resources,
    UsedSlots& used
);

/**
 * @brief Whether an entity, the sky or another asset uses an asset, or another read of its file.
 *
 * @param type      The asset's kind.
 * @param key       The asset handle's key.
 * @param scene     The scene that is searched.
 * @param resources The assets.
 * @return True while something uses the asset.
 */
bool isUsed(AssetType type, StorageIndex key, const Scene& scene, const ResourceManager& resources);

/**
 * @brief The entities that name an asset, or another read of its file, by handle or by name.
 *
 * @param type      The asset's kind.
 * @param key       The asset handle's key.
 * @param scene     The scene that is searched.
 * @param resources The assets.
 * @return The entities, in the scene's order.
 */
std::vector<EntityId> usersOf(
    AssetType type,
    StorageIndex key,
    const Scene& scene,
    const ResourceManager& resources
);

} // namespace AssetUse

} // namespace Vkm::Engine
