#include "mesh/lod_generator.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "cook/import_settings.h"
#include "cook/mesh_gpu_order.h"
#include "debug/error/engine_error_log.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_loader.h"
#include "io/asset/asset_names.h"
#include "mesh/mesh_decimate.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr float MAX_KEPT_SHARE = 0.8f;   ///< A level that keeps more than this share of the triangles of the one drawn before it is not drawn.
constexpr float FIRST_SHARE    = 0.5f;   ///< The share of the mesh's triangles that its first level aims for.
constexpr float SHARE_FALLOFF  = 0.25f;  ///< The share of each level is multiplied by this for the next one.

} // namespace

std::vector<MeshAsset> makeLevels(const MeshAsset& source, const std::vector<float>& shares) {
    std::vector<MeshAsset> levels;
    levels.reserve(shares.size());
    size_t drawn = source.indices.size();
    float  from  = 0.0f;
    for (const float share : shares) {
        Decimation coarser = decimateMesh(source, share);
        // Without a triangle taken away it is as fine as its source.
        const bool decimated = !coarser.mesh.vertices.empty();
        MeshAsset& level     = levels.emplace_back(decimated ? std::move(coarser.mesh) : MeshAsset(source));
        if (decimated) optimizeMeshForGpu(level);
        if (static_cast<float>(level.indices.size()) > static_cast<float>(drawn) * MAX_KEPT_SHARE) continue;
        drawn           = level.indices.size();
        from            = std::max(from, MeshAsset::distanceSpanning(coarser.error));
        level.drawnFrom = from;
    }
    return levels;
}

namespace {

// A level that is held is read again, because its key moves with the list.
MeshHandle loadLevel(ResourceManager& resources, const std::string& name) {
    const MeshHandle held = resources.findByName<MeshAsset>(name);
    if (!held) return loadAsset<MeshAsset>(name, resources);
    reloadAsset(AssetType::Mesh, name, {}, resources);
    resources.edit(held).loading = true;
    return held;
}

} // namespace

void setLevelCount(ResourceManager& resources, MeshHandle mesh, uint32_t count) {
    const std::string name = resources.get(mesh).name();
    const std::string file = AssetName::fileOf(name);
    const std::filesystem::path model = AssetFolder::project().resolve(file);

    ImportSettings settings    = ImportSettings::of(model);
    std::vector<float>& shares = settings.lods[AssetName::partOf(name)];
    while (shares.size() < count) shares.push_back(shares.empty() ? FIRST_SHARE : shares.back() * SHARE_FALLOFF);
    shares.resize(count);
    if (!settings.writeFor(model)) {
        reportError("Asset", AssetName::settingsOf(file), "it could not be written, so the mesh keeps the coarser copies that it has");
        return;
    }

    std::vector<MeshHandle> levels;
    for (uint32_t number = 1; number <= count; ++number) {
        levels.push_back(loadLevel(resources, AssetName::level(name, number)));
    }
    // Not committed, because what the mesh itself draws and bakes is as it was.
    const std::vector<MeshHandle> before = std::exchange(resources.edit(mesh).levels, std::move(levels));
    // A terrain that grows the mesh learns by these commits that it has fewer levels.
    for (size_t i = count; i < before.size(); ++i) {
        MeshAsset* gone = resources.tryEdit(before[i]);
        if (!gone) continue;
        gone->drawnFrom = std::numeric_limits<float>::infinity();
        resources.commit(before[i]);
    }
}

} // namespace Vkm::Engine
