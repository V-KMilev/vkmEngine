#define VKM_LOG_CATEGORY "EDITOR"

#include "session/play_snapshot.h"

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"

namespace Vkm::Engine {

void PlaySnapshot::capture(const Scene& scene, const ResourceManager& resources) {
    m_world.copyFrom(scene);
    m_materials.clear();
    m_terrains.clear();
    m_materials.reserve(resources.countOfType<MaterialAsset>());
    m_terrains.reserve(resources.countOfType<TerrainAsset>());
    resources.forEachOfType<MaterialAsset>([&](MaterialHandle handle, const MaterialAsset& material) {
        if (material.isHidden()) return;
        m_materials.push_back({handle, material.version(), material.cooked(), material.isAsRead(), material});
    });
    resources.forEachOfType<TerrainAsset>([&](TerrainHandle handle, const TerrainAsset& terrain) {
        if (terrain.isHidden()) return;
        m_terrains.push_back({handle, terrain.version(), terrain.cooked(), terrain.isAsRead(), terrain});
    });
    m_assets   = resources.worldAssets();
    m_epoch    = scene.epoch();
    m_hasWorld = true;
}

void PlaySnapshot::restoreInto(Scene& scene, ResourceManager& resources) {
    VKM_ASSERT(m_hasWorld, "PlaySnapshot::restoreInto with no world held");
    if (!m_hasWorld) return;

    scene.swap(m_world);
    // Cleared now, while the code of its behaviors is still loaded.
    m_world.clear();

    const auto putBack = [&resources](auto& kept) {
        const auto* now = resources.tryGet(kept.handle);
        if (!now || now->version() == kept.version) return;
        resources.swapValue(kept.handle, kept.value);
        resources.edit(kept.handle).setCooked(kept.cooked);
        if (kept.asRead) resources.markRead(kept.handle);
    };
    for (Kept<MaterialAsset>& material : m_materials) putBack(material);
    for (Kept<TerrainAsset>& terrain : m_terrains) putBack(terrain);

    resources.dropWorldAssets([&](AssetType type, StorageIndex key) { return !m_assets.has(type, key); });
    size_t lost = 0;
    m_assets.forEach([&](AssetType type, StorageIndex key) {
        if (resources.nameOf(type, key).empty()) ++lost;
    });
    if (lost > 0) LOG_WARNING("%zu asset(s) removed in play do not come back with the scene", lost);
}

void PlaySnapshot::release() {
    m_world.clear();
    m_materials.clear();
    m_terrains.clear();
    m_assets.clear();
    m_hasWorld = false;
}

} // namespace Vkm::Engine
