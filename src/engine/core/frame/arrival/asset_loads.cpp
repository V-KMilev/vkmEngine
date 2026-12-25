#include "core/frame/arrival/asset_loads.h"

#include <algorithm>

#include "resource/asset/mesh_asset.h"
#include "resource/asset/texture_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

size_t assetsLoading(const ResourceManager& resources, uint64_t newest) {
    size_t count = 0;
    const auto see = [&](const auto& asset) { count += asset.loading && asset.uid() <= newest; };
    resources.forEachOfType<MeshAsset>([&](MeshHandle, const MeshAsset& mesh) { see(mesh); });
    resources.forEachOfType<TextureAsset>([&](TextureHandle, const TextureAsset& texture) { see(texture); });
    return count;
}

uint64_t newestLoad(const ResourceManager& resources) {
    uint64_t newest = 0;
    const auto see = [&newest](const auto& asset) {
        if (asset.loading) newest = std::max(newest, asset.uid());
    };
    resources.forEachOfType<MeshAsset>([&](MeshHandle, const MeshAsset& mesh) { see(mesh); });
    resources.forEachOfType<TextureAsset>([&](TextureHandle, const TextureAsset& texture) { see(texture); });
    return newest;
}

} // namespace Vkm::Engine
