#define VKM_LOG_CATEGORY "COOK"

#include "mesh/lod_generator.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_log/logger.h"

#include "cook/import_settings.h"
#include "debug/error/engine_error_log.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "mesh/mesh_decimate.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr float MAX_KEPT_SHARE      = 0.8f;     ///< A level that keeps more than this share of the triangles of the level before it is dropped.
constexpr float SWITCH_ERROR_PIXELS = 1.0f;     ///< A level is used from the distance at which its error covers this many pixels of the image LOD's distances are meant for.
constexpr float FIRST_RATIO         = 0.5f;     ///< The share of the source's triangles that the first level aims for.
constexpr float RATIO_FALLOFF       = 0.25f;    ///< The ratio of each level is multiplied by this for the next one.

float switchDistance(float error) {
    return LOD::distanceSpanning(error) / SWITCH_ERROR_PIXELS;
}

void writeLevels(const std::string& base, const std::vector<float>& shares) {
    const std::string file = AssetName::fileOf(base);
    if (!AssetName::isModel(file) || AssetName::partOf(base).empty()) {
        LOG_WARNING(
            "generateLOD: '%s' is no part of a model file, so its levels are not kept past this session",
            base.c_str()
        );
        return;
    }
    const std::filesystem::path path = AssetFolder::project().resolve(file);
    ImportSettings settings = ImportSettings::of(path);
    settings.lods[AssetName::partOf(base)] = shares;
    if (!settings.writeFor(path)) LOG_ERROR("generateLOD: the levels of '%s' were not written", base.c_str());
}

} // namespace

LOD generateLOD(ResourceManager& resources, MeshHandle source, uint32_t extraLevels) {
    LOD lod;
    if (!source) {
        LOG_WARNING("generateLOD: unresolved source mesh");
        return lod;
    }

    const MeshAsset& sourceMesh = resources.get(source);
    if (sourceMesh.indices.size() < 3) {
        LOG_WARNING("generateLOD: source '%s' has no triangles", sourceMesh.name().c_str());
        return lod;
    }

    const std::string baseName = sourceMesh.name();

    float ratio = FIRST_RATIO;
    size_t previousTriangles = sourceMesh.indices.size() / 3;

    std::vector<float> shares;
    for (uint32_t level = 1; level <= extraLevels; ++level) {
        // The source is looked up again for each level, because adding an asset can move the storage.
        const float share    = ratio;
        Decimation decimated = decimateMesh(resources.get(source), share);
        ratio *= RATIO_FALLOFF;

        const size_t triangles = decimated.mesh.indices.size() / 3;
        if (triangles < 1 || static_cast<float>(triangles) > previousTriangles * MAX_KEPT_SHARE) {
            LOG_INFO(
                "generateLOD: '%s' level %u dropped (%zu -> %zu triangles is not a reduction)",
                baseName.c_str(),
                level,
                previousTriangles,
                triangles
            );
            continue;
        }

        // The number counts the levels that are kept, because the settings of the file list only their shares.
        const std::string name = LOD::levelName(baseName, static_cast<uint32_t>(lod.levels.size() + 1));
        shares.push_back(share);

        // A mesh that already has this name is replaced in place.
        const MeshHandle handle = resources.add(std::move(decimated.mesh), name);

        // A level never starts nearer than the one before it, even when its error is smaller.
        const float floor = lod.levels.empty() ? 0.0f : lod.levels.back().fromDistance;
        lod.levels.push_back({handle, std::max(switchDistance(decimated.error), floor)});
        previousTriangles = triangles;
    }

    LOG_INFO("generateLOD: '%s' -> %zu coarser level(s)", baseName.c_str(), lod.levels.size());
    writeLevels(baseName, shares);
    return lod;
}

} // namespace Vkm::Engine
