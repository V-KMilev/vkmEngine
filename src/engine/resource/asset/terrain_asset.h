#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "resource/resource.h"
#include "resource/asset_ref.h"
#include "resource/handle.h"

#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

inline constexpr size_t PLANT_LEVELS = 2;  ///< The most coarser levels that a plant's mesh may have: `LOD::levelName(mesh, 1)` up to this one, where they exist.

/**
 * @brief One part of a plant that a terrain grows: a mesh, its material and its place in the plant.
 */
struct TerrainPlantPart {
    AssetRef<MeshAsset>     mesh;
    AssetRef<MaterialAsset> material;
    glm::mat4               local{1.0f};  ///< The part's place in the plant.
};

/**
 * @brief One kind of plant, which a terrain grows where its density is painted.
 *
 * The same terrain grows the same plants on every machine.
 */
struct TerrainFoliage {
    std::vector<TerrainPlantPart> parts;                   ///< The parts of one plant.
    std::vector<uint8_t>          density;                 ///< One value for each grid vertex: 255 is perSquareMeter, 0 is no plants.
    float                         perSquareMeter = 1.0f;   ///< How many plants grow in a square meter at full density.
    float                         minScale       = 0.8f;   ///< The smallest size of a plant, as a multiple of its own.
    float                         maxScale       = 1.2f;   ///< The largest size of a plant, as a multiple of its own.
    float                         maxDistance    = 60.0f;  ///< Plants farther than this from the eye are not drawn, in meters.
    uint32_t                      seed           = 0;      ///< Decides where each plant stands, how it turns and how large it is.
    bool                          castShadows    = false;
};

/**
 * @brief A terrain: a square grid of heights, four materials painted over it, and the plants that grow on it.
 *
 * The grid is centered on its entity. Vertex (i, j) is at x = (i / (resolution - 1) - 0.5) * size, z is the same with j, and its height is the local Y.
 */
struct TerrainAsset : public Resource {
    static constexpr uint32_t MIN_RESOLUTION = 33;    ///< The fewest grid vertices a side, which make one chunk.
    static constexpr uint32_t MAX_RESOLUTION = 1025;  ///< The most grid vertices a side.
    static constexpr uint32_t MAX_FOLIAGE    = 8;     ///< The most plant layers.

    static constexpr uint32_t WEIGHTS_PER_VERTEX = MaterialAsset::MAX_LAYERS;  ///< One for each layer.

    uint32_t resolution = 129;    ///< Grid vertices a side: 2^n + 1, from MIN_RESOLUTION to MAX_RESOLUTION.
    float    size       = 64.0f;  ///< Meters a side.

    std::vector<float>   heights;  ///< In meters above the entity, resolution^2 of them, row by row along X.
    std::vector<uint8_t> weights;  ///< Each vertex's share of each layer, WEIGHTS_PER_VERTEX for each vertex, in the vertices' order.

    std::array<AssetRef<MaterialAsset>, MaterialAsset::MAX_LAYERS> layers{};                             ///< The material of each layer. Where a layer without one is painted, the ground is black.
    std::array<float, MaterialAsset::MAX_LAYERS>                   layerTiling{4.0f, 4.0f, 4.0f, 4.0f};  ///< How many meters one repeat of each layer's maps covers. It replaces the uvScale of the layer's material.

    std::vector<TerrainFoliage> foliage;  ///< The plant layers, at most MAX_FOLIAGE.

    /// The distance between neighboring grid vertices, in meters.
    float spacing() const { return size / static_cast<float>(resolution - 1); }

    /// How many vertices the grid has.
    size_t vertexCount() const { return static_cast<size_t>(resolution) * resolution; }

    /**
     * @brief Whether a terrain may have a number of vertices a side.
     *
     * @param resolution Grid vertices a side.
     * @return True for 2^n + 1 from MIN_RESOLUTION to MAX_RESOLUTION.
     */
    static bool validResolution(uint32_t resolution);

    /**
     * @brief Whether heights and weights have the size that resolution asks for.
     *
     * @return True when resolution is valid and both arrays have that size.
     */
    bool hasValidGrid() const;

    /**
     * @brief The height of the ground at a point, exactly as it is drawn.
     *
     * @param x Local meters along X; clamped to the grid.
     * @param z Local meters along Z; clamped to the grid.
     * @return The height in local meters.
     */
    float heightAt(float x, float z) const;

    /**
     * @brief The layer painted strongest at a point, of the shares blended there as they are drawn.
     *
     * Of equal shares, the lower layer.
     *
     * @param x Local meters along X; clamped to the grid.
     * @param z Local meters along Z; clamped to the grid.
     * @return The layer's index, or none for a terrain with a fault (findTerrainFault), which is not drawn.
     */
    std::optional<uint32_t> strongestLayerAt(float x, float z) const;

    /**
     * @brief Change how many vertices the grid has a side, over the same size.
     *
     * The shape, the paint and the plants stay, and every old vertex that the new grid still has keeps its height.
     *
     * @param to The new number of grid vertices a side.
     * @return False, with nothing changed, when @p to or the present grid is not valid.
     */
    bool resample(uint32_t to);

    /**
     * @brief The surface normal at a grid vertex, worked out from the heights of its neighbors.
     *
     * @param i Along X, clamped to the grid.
     * @param j Along Z, clamped to the grid.
     * @return The unit normal, in local space.
     */
    glm::vec3 normalAt(int i, int j) const;

    /**
     * @brief Call back for each asset that the terrain names, in the order of its file: the layers' materials, then the mesh and material of each plant part.
     *
     * Empty handles are skipped.
     *
     * @param material Called with each material, once for each time it is named.
     * @param mesh     Called with each mesh, once for each time it is named.
     */
    void forEachReference(
        const std::function<void(MaterialHandle)>& material,
        const std::function<void(MeshHandle)>& mesh
    ) const;
};

/**
 * @brief The surface that a grid of heights makes.
 *
 * The heights are read through a function, so that it serves a TerrainAsset and a copy of a part of one (TerrainWindow).
 */
namespace TerrainSurface {

/**
 * @brief The height at a point of a grid.
 *
 * Each grid square is two triangles, split along its diagonal from (i, j) to (i + 1, j + 1).
 *
 * @param resolution Grid vertices a side, at least two.
 * @param size       Meters a side.
 * @param x          Local meters along X; clamped to the grid.
 * @param z          Local meters along Z; clamped to the grid.
 * @param heightOf   Returns the height of grid vertex (i, j).
 * @return The height in local meters.
 */
template <typename HeightOf>
float heightAt(uint32_t resolution, float size, float x, float z, const HeightOf& heightOf) {
    const int last = static_cast<int>(resolution) - 1;
    // The point on the far edge belongs to the last square.
    const float gx = std::clamp((x / size + 0.5f) * static_cast<float>(last), 0.0f, static_cast<float>(last));
    const float gz = std::clamp((z / size + 0.5f) * static_cast<float>(last), 0.0f, static_cast<float>(last));
    const int   i  = std::min(static_cast<int>(gx), last - 1);
    const int   j  = std::min(static_cast<int>(gz), last - 1);
    const float fx = gx - static_cast<float>(i);
    const float fz = gz - static_cast<float>(j);

    const float h00 = heightOf(i, j);
    const float h10 = heightOf(i + 1, j);
    const float h01 = heightOf(i, j + 1);
    const float h11 = heightOf(i + 1, j + 1);
    // Which of the two triangles the point is in depends on its side of the diagonal.
    return fx >= fz ? h00 + fx * (h10 - h00) + fz * (h11 - h10)
                    : h00 + fz * (h01 - h00) + fx * (h11 - h01);
}

/**
 * @brief The surface normal at a vertex of a grid, from the slope between its neighbors on both sides, or from one neighbor at the grid's edge.
 *
 * Where the ground on one side is level, the vertex is level along that axis, so level ground is lit as level up to the edge of a ditch.
 *
 * @param resolution Grid vertices a side, at least two.
 * @param size       Meters a side.
 * @param i          Along X, clamped to the grid.
 * @param j          Along Z, clamped to the grid.
 * @param heightOf   Returns the height of grid vertex (i, j).
 * @return The unit normal, in local space.
 */
template <typename HeightOf>
glm::vec3 normalAt(uint32_t resolution, float size, int i, int j, const HeightOf& heightOf) {
    const int last = static_cast<int>(resolution) - 1;
    const float spacing = size / static_cast<float>(resolution - 1);
    i = std::clamp(i, 0, last);
    j = std::clamp(j, 0, last);
    const int i0     = std::max(i - 1, 0);
    const int i1     = std::min(i + 1, last);
    const int j0     = std::max(j - 1, 0);
    const int j1     = std::min(j + 1, last);
    const float here = heightOf(i, j);
    const auto slope = [&](float before, float after, int cells) {
        const bool besideLevel = cells == 2 && (before == here || after == here);
        return besideLevel ? 0.0f : (after - before) / (static_cast<float>(cells) * spacing);
    };
    const float dx = slope(heightOf(i0, j), heightOf(i1, j), i1 - i0);
    const float dz = slope(heightOf(i, j0), heightOf(i, j1), j1 - j0);
    return glm::normalize(glm::vec3(-dx, 1.0f, -dz));
}

} // namespace TerrainSurface

/**
 * @brief Find why a terrain can be neither drawn nor collided with: its grid is not valid (TerrainAsset::hasValidGrid), its size is not a positive length, or it has more plant layers than MAX_FOLIAGE.
 *
 * @param terrain The terrain to check.
 * @return The first fault found, worded to follow "can be neither drawn nor collided - ", or an empty string when there is none.
 */
std::string findTerrainFault(const TerrainAsset& terrain);

using TerrainHandle = Handle<TerrainAsset>;

} // namespace Vkm::Engine
