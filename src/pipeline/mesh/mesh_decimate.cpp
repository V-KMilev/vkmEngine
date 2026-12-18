#define VKM_LOG_CATEGORY "COOK"

#include "mesh/mesh_decimate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numeric>
#include <string>
#include <vector>

#include <meshoptimizer.h>

#include "vkm_log/logger.h"

namespace Vkm::Engine {

namespace {

constexpr float MAX_LEVEL_DEVIATION = 0.05f;  ///< How far a level may move the surface, as a share of the mesh's size.
constexpr float NORMAL_WEIGHT       = 0.5f;   ///< As gltfpack sets it. With it, a crease is kept longer than a flat area.

static_assert(sizeof(Vertex) == 12 * sizeof(float), "a vertex compared byte by byte is its floats alone");

// The result of the simplifier depends on the order of its input. In this fixed order, a mesh from an import and the same mesh from its cooked file give the same level.
MeshAsset canonicalOrder(const MeshAsset& src) {
    const auto before = [&](uint32_t a, uint32_t b) {
        const int byVertex = std::memcmp(&src.vertices[a], &src.vertices[b], sizeof(Vertex));
        if (byVertex != 0 || src.lightmapUVs.empty()) return byVertex < 0;
        return std::memcmp(&src.lightmapUVs[a], &src.lightmapUVs[b], sizeof(glm::vec2)) < 0;
    };
    std::vector<uint32_t> order(src.vertices.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), before);

    MeshAsset out;
    std::vector<uint32_t> remap(src.vertices.size());
    for (size_t i = 0; i < order.size(); ++i) {
        if (i == 0 || before(order[i - 1], order[i])) {
            out.vertices.push_back(src.vertices[order[i]]);
            if (!src.lightmapUVs.empty()) out.lightmapUVs.push_back(src.lightmapUVs[order[i]]);
        }
        remap[order[i]] = static_cast<uint32_t>(out.vertices.size() - 1);
    }

    std::vector<std::array<uint32_t, 3>> triangles(src.indices.size() / 3);
    for (size_t t = 0; t < triangles.size(); ++t) {
        std::array<uint32_t, 3>& corners = triangles[t];
        for (size_t c = 0; c < 3; ++c) corners[c] = remap[src.indices[t * 3 + c]];
        // Rotated and not sorted, so that the triangle keeps its winding.
        std::rotate(corners.begin(), std::min_element(corners.begin(), corners.end()), corners.end());
    }
    std::sort(triangles.begin(), triangles.end());
    out.indices.reserve(src.indices.size());
    for (const std::array<uint32_t, 3>& corners : triangles) {
        out.indices.insert(out.indices.end(), corners.begin(), corners.end());
    }
    return out;
}

void compactVertices(const MeshAsset& base, MeshAsset& level) {
    std::vector<unsigned int> remap(base.vertices.size());
    const size_t used = meshopt_optimizeVertexFetchRemap(
        remap.data(),
        level.indices.data(),
        level.indices.size(),
        base.vertices.size()
    );
    meshopt_remapIndexBuffer(level.indices.data(), level.indices.data(), level.indices.size(), remap.data());
    level.vertices.resize(base.vertices.size());
    meshopt_remapVertexBuffer(
        level.vertices.data(),
        base.vertices.data(),
        base.vertices.size(),
        sizeof(Vertex),
        remap.data()
    );
    level.vertices.resize(used);
    if (!base.lightmapUVs.empty()) {
        level.lightmapUVs.resize(base.lightmapUVs.size());
        meshopt_remapVertexBuffer(
            level.lightmapUVs.data(),
            base.lightmapUVs.data(),
            base.lightmapUVs.size(),
            sizeof(glm::vec2),
            remap.data()
        );
        level.lightmapUVs.resize(used);
    }
}

} // namespace

Decimation decimateMesh(const MeshAsset& src, float ratio) {
    // A level without its skin would show the bind pose while the full mesh is animated.
    if (!src.skin.empty()) {
        LOG_WARNING(
            "'%s' is skinned; a level would drop its bindings, so it is not decimated",
            src.name().c_str()
        );
        return {};
    }
    if (src.vertices.empty() || src.indices.size() < 3 || !(ratio > 0.0f && ratio < 1.0f)) return {};
    if (const std::string fault = findMeshFault(src); !fault.empty()) {
        LOG_WARNING("'%s' is malformed (%s); it is not decimated", src.name().c_str(), fault.c_str());
        return {};
    }
    const MeshAsset base = canonicalOrder(src);

    const size_t triangles   = base.indices.size() / 3;
    const size_t targetCount = static_cast<size_t>(static_cast<float>(triangles) * ratio) * 3;
    const float  weights[3]  = {NORMAL_WEIGHT, NORMAL_WEIGHT, NORMAL_WEIGHT};

    Decimation level;
    level.mesh.indices.resize(base.indices.size());
    float relativeError = 0.0f;
    const size_t kept   = meshopt_simplifyWithAttributes(
        level.mesh.indices.data(),
        base.indices.data(),
        base.indices.size(),
        &base.vertices[0].position.x,
        base.vertices.size(),
        sizeof(Vertex),
        &base.vertices[0].normal.x,
        sizeof(Vertex),
        weights,
        3,
        nullptr,
        targetCount,
        MAX_LEVEL_DEVIATION,
        meshopt_SimplifyPrune,
        &relativeError
    );
    if (kept == 0 || kept >= base.indices.size()) return {};
    level.mesh.indices.resize(kept);

    level.error = relativeError * meshopt_simplifyScale(
        &base.vertices[0].position.x,
        base.vertices.size(),
        sizeof(Vertex)
    );
    compactVertices(base, level.mesh);
    level.mesh.material     = src.material;
    level.mesh.chartsOf     = src.chartsOf;
    level.mesh.lightmapSide = src.lightmapSide;
    level.mesh.computeAndSetBounds();
    return level;
}

} // namespace Vkm::Engine
