#include "system/terrain/terrain_chunks.h"

#include <algorithm>
#include <functional>
#include <utility>

#include "core/frame/terrain_frame.h"
#include "system/terrain/terrain_window.h"

namespace Vkm::Engine::TerrainChunks {

namespace {

constexpr float SKIRT_STEPS = 4.0f;  ///< How far a level's skirt hangs below its rim at least, in its own grid steps.

struct LevelGrid {
    uint32_t fromI = 0;  ///< Its first grid vertex along X.
    uint32_t fromJ = 0;  ///< Along Z.
    uint32_t step  = 1;  ///< Grid steps between its own vertices.
    uint32_t n     = 0;  ///< Its own vertices a side.
};

void addVertices(MeshAsset& mesh, const TerrainWindow& window, const LevelGrid& grid) {
    const float spacing = window.spacing();
    const float half    = 0.5f * window.size;
    const float texels  = static_cast<float>(window.resolution);
    for (uint32_t b = 0; b < grid.n; ++b) {
        for (uint32_t a = 0; a < grid.n; ++a) {
            const uint32_t i = grid.fromI + a * grid.step;
            const uint32_t j = grid.fromJ + b * grid.step;
            Vertex v;
            v.position = {
                static_cast<float>(i) * spacing - half,
                window.height(static_cast<int>(i), static_cast<int>(j)),
                static_cast<float>(j) * spacing - half
            };
            v.normal = window.normalAt(static_cast<int>(i), static_cast<int>(j));
            v.uv     = {(static_cast<float>(i) + 0.5f) / texels, (static_cast<float>(j) + 0.5f) / texels};
            // Along +U, which is +X. V runs along +Z, against cross(normal, tangent), hence the handedness.
            v.tangent = glm::vec4(glm::normalize(glm::vec3(1.0f, 0.0f, 0.0f) - v.normal * v.normal.x), -1.0f);
            mesh.vertices.push_back(v);
            mesh.lightmapUVs.emplace_back(
                glm::vec2(a * grid.step, b * grid.step) / static_cast<float>(CELLS)
            );
        }
    }
}

// Split along the diagonal heightAt reads.
void addSquares(MeshAsset& mesh, uint32_t n) {
    for (uint32_t b = 0; b + 1 < n; ++b) {
        for (uint32_t a = 0; a + 1 < n; ++a) {
            const uint32_t v00 = b * n + a;
            const uint32_t v10 = v00 + 1;
            const uint32_t v01 = v00 + n;
            const uint32_t v11 = v01 + 1;
            mesh.indices.insert(mesh.indices.end(), {v00, v11, v10, v00, v01, v11});
        }
    }
}

// The strip faces both ways, as either side of it may be the one a gap shows.
void addSkirt(MeshAsset& mesh, uint32_t n, float least, const std::function<uint32_t(uint32_t)>& rim) {
    float low  = mesh.vertices[rim(0)].position.y;
    float high = low;
    for (uint32_t k = 1; k < n; ++k) {
        low  = std::min(low, mesh.vertices[rim(k)].position.y);
        high = std::max(high, mesh.vertices[rim(k)].position.y);
    }
    const float drop  = std::max(least, high - low);
    const auto  below = static_cast<uint32_t>(mesh.vertices.size());
    for (uint32_t k = 0; k < n; ++k) {
        Vertex v = mesh.vertices[rim(k)];
        v.position.y -= drop;
        mesh.vertices.push_back(v);
        mesh.lightmapUVs.push_back(mesh.lightmapUVs[rim(k)]);
    }
    for (uint32_t k = 0; k + 1 < n; ++k) {
        const uint32_t top0 = rim(k);
        const uint32_t top1 = rim(k + 1);
        const uint32_t low0 = below + k;
        const uint32_t low1 = below + k + 1;
        mesh.indices.insert(mesh.indices.end(), {top0, top1, low1, top0, low1, low0});
        mesh.indices.insert(mesh.indices.end(), {top0, low1, top1, top0, low0, low1});
    }
}

} // namespace

uint32_t perSide(uint32_t resolution) {
    return (resolution - 1) / CELLS;
}

MeshAsset build(const TerrainWindow& window, uint32_t cx, uint32_t cz, uint32_t level) {
    const uint32_t step = 1u << level;
    const LevelGrid grid{cx * CELLS, cz * CELLS, step, CELLS / step + 1};
    const uint32_t n = grid.n;

    MeshAsset mesh;
    mesh.vertices.reserve(static_cast<size_t>(n) * n + 4 * n);
    mesh.lightmapUVs.reserve(static_cast<size_t>(n) * n + 4 * n);
    mesh.indices.reserve(static_cast<size_t>(n - 1) * (n - 1) * 6 + 4 * (n - 1) * 12);
    addVertices(mesh, window, grid);
    addSquares(mesh, n);

    // A rim shared with another chunk has a skirt. A coarser neighbor's edge strays from this rim by no more than the rim rises along it, so the skirt hangs at least that far.
    const float    least = SKIRT_STEPS * window.spacing() * static_cast<float>(step);
    const uint32_t last  = perSide(window.resolution) - 1;
    if (cz > 0)    addSkirt(mesh, n, least, [&](uint32_t k) { return k; });
    if (cz < last) addSkirt(mesh, n, least, [&](uint32_t k) { return (n - 1) * n + k; });
    if (cx > 0)    addSkirt(mesh, n, least, [&](uint32_t k) { return k * n; });
    if (cx < last) addSkirt(mesh, n, least, [&](uint32_t k) { return k * n + n - 1; });

    mesh.computeAndSetBounds();
    return mesh;
}

TextureAsset weightMap(uint32_t resolution, std::vector<uint8_t> weights) {
    TextureAsset map;
    map.params.width  = resolution;
    map.params.height = resolution;
    map.pixelData     = std::move(weights);
    return map;
}

MaterialAsset material(const TerrainAsset& terrain, TextureHandle weights) {
    MaterialAsset material;
    material.layerWeights = weights;
    for (size_t l = 0; l < material.layers.size(); ++l) {
        material.layers[l]      = terrain.layers[l];
        material.layerTiling[l] = glm::vec2(terrain.size / std::max(terrain.layerTiling[l], 0.01f));
    }
    return material;
}

} // namespace Vkm::Engine::TerrainChunks
