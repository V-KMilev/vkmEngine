#define VKM_LOG_CATEGORY "COOK"

#include "mesh/lod_generator.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <utility>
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

// Empty for a mesh that is no part of a model file.
std::filesystem::path modelOf(const std::string& mesh) {
    const std::string file = AssetName::fileOf(mesh);
    if (!AssetName::isModel(file) || AssetName::partOf(mesh).empty()) return {};
    return AssetFolder::project().resolve(file);
}

// The cook makes the levels again from the list in the settings of the model's file.
void writeLevels(
    const ImportSettings& settings,
    const std::filesystem::path& model,
    const std::string& mesh
) {
    if (model.empty()) {
        LOG_WARNING(
            "generateLOD: '%s' is no part of a model file, so its levels are not kept past this session",
            mesh.c_str()
        );
    } else if (!settings.writeFor(model)) {
        reportError(
            "Asset",
            AssetName::settingsOf(AssetName::fileOf(mesh)),
            "the levels of " + AssetName::partOf(mesh) + " were not written, so they last this session only"
        );
    }
}

} // namespace

std::vector<LODLevel> generateLOD(ResourceManager& resources, MeshHandle source, uint32_t extraLevels) {
    std::vector<LODLevel> levels;
    if (!source) {
        LOG_WARNING("generateLOD: unresolved source mesh");
        return levels;
    }

    const MeshAsset& sourceMesh = resources.get(source);
    if (sourceMesh.indices.size() < 3) {
        LOG_WARNING("generateLOD: source '%s' has no triangles", sourceMesh.name().c_str());
        return levels;
    }

    const std::string baseName = sourceMesh.name();
    const std::filesystem::path model = modelOf(baseName);
    ImportSettings settings = model.empty() ? ImportSettings{} : ImportSettings::of(model);

    // What the file lists stays as it is, because other entities and scenes name those levels.
    std::vector<float>& shares = settings.lods[AssetName::partOf(baseName)];
    const size_t listed = shares.size();

    float ratio = shares.empty() ? FIRST_RATIO : shares.back() * RATIO_FALLOFF;
    size_t previousTriangles = sourceMesh.indices.size() / 3;

    for (uint32_t level = 1; level <= extraLevels; ++level) {
        const bool  isListed = level <= listed;
        const float share    = isListed ? shares[level - 1] : ratio;
        if (!isListed) ratio *= RATIO_FALLOFF;

        // The source is looked up again for each level, because adding an asset can move the storage.
        Decimation decimated = decimateMesh(resources.get(source), share);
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

        // The number is the place of the share in the list, by which the cook names the level.
        if (!isListed) shares.push_back(share);
        const size_t number    = isListed ? level : shares.size();
        const std::string name = LOD::levelName(baseName, static_cast<uint32_t>(number));

        // A mesh that already has this name is replaced in place.
        const MeshHandle handle = resources.add(std::move(decimated.mesh), name);

        // A level never starts nearer than the one before it, even when its error is smaller.
        const float floor = levels.empty() ? 0.0f : levels.back().fromDistance;
        levels.push_back({handle, std::max(switchDistance(decimated.error), floor)});
        previousTriangles = triangles;
    }

    LOG_INFO("generateLOD: '%s' -> %zu coarser level(s)", baseName.c_str(), levels.size());
    if (shares.size() > listed) writeLevels(settings, model, baseName);
    return levels;
}

} // namespace Vkm::Engine
