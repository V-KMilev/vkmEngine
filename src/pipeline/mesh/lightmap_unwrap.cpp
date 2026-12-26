#define VKM_LOG_CATEGORY "COOK"

#include "mesh/lightmap_unwrap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <meshoptimizer.h>
#include <xatlas.h>

#include "vkm_log/logger.h"

#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/mesh.h"
#include "ecs/scene.h"
#include "io/asset/asset_names.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

using Atlas = std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)>;

constexpr size_t PIECE_TRIANGLES = 8192;  ///< How many triangles xatlas makes charts of at once. Its time grows with their square, and it can only be ended between two pieces, but no chart crosses from one piece to the next.

double surfaceArea(const MeshAsset& mesh) {
    double area = 0.0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3& a = mesh.vertices[mesh.indices[i]].position;
        const glm::vec3& b = mesh.vertices[mesh.indices[i + 1]].position;
        const glm::vec3& c = mesh.vertices[mesh.indices[i + 2]].position;
        area += 0.5 * static_cast<double>(glm::length(glm::cross(b - a, c - a)));
    }
    return area;
}

// The piece of each triangle. A piece is a compact block of the mesh, so that few charts end at its border.
std::vector<uint32_t> cutIntoPieces(const MeshAsset& mesh) {
    std::vector<glm::vec3> centers;
    centers.reserve(mesh.indices.size() / 3);
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const glm::vec3& a = mesh.vertices[mesh.indices[i]].position;
        const glm::vec3& b = mesh.vertices[mesh.indices[i + 1]].position;
        const glm::vec3& c = mesh.vertices[mesh.indices[i + 2]].position;
        centers.push_back((a + b + c) / 3.0f);
    }
    std::vector<uint32_t> triangles(centers.size());
    meshopt_spatialClusterPoints(triangles.data(), &centers[0].x, centers.size(), sizeof(glm::vec3), PIECE_TRIANGLES);

    std::vector<uint32_t> pieces(triangles.size());
    for (size_t i = 0; i < triangles.size(); ++i) pieces[triangles[i]] = static_cast<uint32_t>(i / PIECE_TRIANGLES);
    return pieces;
}

bool report(xatlas::ProgressCategory, int, void* progress) {
    return (*static_cast<const UnwrapProgress*>(progress))();
}

// Null when xatlas refused the mesh, which is logged, or when progress ended it.
Atlas packCharts(const MeshAsset& mesh, double area, const std::string& name, const UnwrapProgress& progress) {
    bool ended = false;
    const UnwrapProgress watched = [&] {
        ended = ended || (progress && !progress());
        return !ended;
    };
    if (!watched()) return Atlas(nullptr, &xatlas::Destroy);
    Atlas atlas(xatlas::Create(), &xatlas::Destroy);
    xatlas::SetProgressCallback(atlas.get(), &report, const_cast<UnwrapProgress*>(&watched));
    const std::vector<uint32_t> pieces = cutIntoPieces(mesh);
    xatlas::MeshDecl decl;
    decl.vertexCount          = static_cast<uint32_t>(mesh.vertices.size());
    decl.vertexPositionData   = &mesh.vertices[0].position;
    decl.vertexPositionStride = sizeof(Vertex);
    decl.vertexNormalData     = &mesh.vertices[0].normal;
    decl.vertexNormalStride   = sizeof(Vertex);
    decl.indexCount           = static_cast<uint32_t>(mesh.indices.size());
    decl.indexData            = mesh.indices.data();
    decl.indexFormat          = xatlas::IndexFormat::UInt32;
    decl.faceMaterialData     = pieces.data();
    if (xatlas::AddMesh(atlas.get(), decl) != xatlas::AddMeshError::Success) {
        LOG_WARNING("xatlas refused '%s'; it is lit live", name.c_str());
        return Atlas(nullptr, &xatlas::Destroy);
    }

    xatlas::PackOptions pack;
    pack.padding       = MeshAsset::LIGHTMAP_PACK_PADDING;
    pack.texelsPerUnit = static_cast<float>(MeshAsset::LIGHTMAP_PACK_TEXELS * std::sqrt(0.5 / area));
    xatlas::ComputeCharts(atlas.get());
    if (!ended) xatlas::PackCharts(atlas.get(), pack);
    if (ended) return Atlas(nullptr, &xatlas::Destroy);
    if (atlas->atlasCount != 1 || !(std::max(atlas->width, atlas->height) > 0)) {
        LOG_WARNING("xatlas could not pack '%s'; it is lit live", name.c_str());
        return Atlas(nullptr, &xatlas::Destroy);
    }
    return atlas;
}

void applyUnwrap(MeshAsset& mesh, const xatlas::Atlas& atlas, const std::string& name) {
    const xatlas::Mesh& unwrapped = atlas.meshes[0];
    const uint32_t side = std::max(atlas.width, atlas.height);
    std::vector<Vertex>    vertices(unwrapped.vertexCount);
    std::vector<glm::vec2> uvs(unwrapped.vertexCount);

    for (uint32_t i = 0; i < unwrapped.vertexCount; ++i) {
        const xatlas::Vertex& v = unwrapped.vertexArray[i];
        vertices[i] = mesh.vertices[v.xref];
        uvs[i]      = glm::vec2(v.uv[0], v.uv[1]) / static_cast<float>(side);
    }
    mesh.indices.assign(unwrapped.indexArray, unwrapped.indexArray + unwrapped.indexCount);
    mesh.vertices     = std::move(vertices);
    mesh.lightmapUVs  = std::move(uvs);
    mesh.lightmapSide = side;
    mesh.chartsOf     = name;
}

std::string fullMeshOf(const std::string& name) {
    return name.substr(0, name.find(':', AssetName::fileOf(name).size() + 1));
}

} // namespace

bool unwrapLightmap(MeshAsset& mesh, const std::string& name, const UnwrapProgress& progress) {
    if (!mesh.skin.empty() || mesh.indices.size() < 3) return false;
    if (const std::string fault = findMeshFault(mesh); !fault.empty()) {
        LOG_WARNING("'%s' is malformed (%s); it is lit live", name.c_str(), fault.c_str());
        return false;
    }
    const double area = surfaceArea(mesh);
    if (!(area > 0.0)) {
        LOG_WARNING("'%s' has no surface to unwrap; it is lit live", name.c_str());
        return false;
    }
    const Atlas atlas = packCharts(mesh, area, name, progress);
    if (atlas) applyUnwrap(mesh, *atlas, name);
    return atlas != nullptr;
}

std::vector<std::string> meshesToUnwrap(const Scene& scene, const ResourceManager& resources) {
    std::set<std::string> names;
    const auto want = [&](MeshHandle drawn, MaterialHandle painted) {
        const MeshAsset* mesh = resources.tryGet(drawn);
        const MaterialAsset* material = resources.tryGet(painted);
        if (!mesh || !material || material->type != MaterialType::Opaque) return;
        // A mesh that has no file cannot be cooked.
        if (mesh->isHidden() || AssetName::kindOf(mesh->name()) != AssetType::Mesh) return;
        if (!mesh->loading && mesh->skin.empty() && mesh->lightmapUVs.empty()) names.insert(fullMeshOf(mesh->name()));
    };
    scene.forEach<Mesh>([&](EntityId, const Mesh& mesh) {
        if (!mesh.movable) want(mesh.mesh, mesh.material);
    });
    scene.forEach<Terrain>([&](EntityId, const Terrain& ground) {
        const TerrainAsset* terrain = resources.tryGet(ground.terrain);
        if (!terrain) return;
        for (const TerrainFoliage& plant : terrain->foliage) {
            for (const TerrainPlantPart& part : plant.parts) want(part.mesh, part.material);
        }
    });
    return {names.begin(), names.end()};
}

} // namespace Vkm::Engine
