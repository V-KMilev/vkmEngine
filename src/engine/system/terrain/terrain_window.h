#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "resource/asset/terrain_asset.h"
#include "resource/resource.h"

namespace Vkm::Engine {

/**
 * @brief A copy of a square of a terrain's grid, its heights and plant layers, from which the thread pool makes a chunk's levels and a tile's plants while the terrain may change.
 *
 * Read by the terrain's grid vertex indices, inside the square. Its surface is the terrain's (TerrainSurface) where the square holds what a read needs.
 */
struct TerrainWindow {
    /// What TerrainPlants::grow reads of a plant layer in the square.
    struct Layer {
        std::vector<uint8_t> density;                ///< The square's, row by row; empty where the layer grows nothing (TerrainPlants::grows).
        float                perSquareMeter = 0.0f;
        float                minScale       = 0.0f;
        float                maxScale       = 0.0f;
        uint32_t             seed           = 0;
    };

    GridRegion         square;             ///< The grid vertices it holds, ends included, on the grid.
    uint32_t           resolution = 0;     ///< The terrain's grid vertices a side.
    float              size       = 0.0f;  ///< The terrain's meters a side.
    std::vector<float> heights;            ///< The square's, row by row.
    std::vector<Layer> layers;             ///< One per plant layer of the terrain, in order.

    /**
     * @brief Copies @p square of @p terrain, as far as it lies on the grid.
     *
     * @param terrain A terrain with no fault (findTerrainFault).
     * @param square  Grid vertices, ends included.
     * @return The copy.
     */
    static TerrainWindow of(const TerrainAsset& terrain, const GridRegion& square);

    /// Meters between neighboring grid vertices.
    float spacing() const { return size / static_cast<float>(resolution - 1); }

    /// Grid vertex (@p i, @p j)'s height, inside the square.
    float height(int i, int j) const;

    /// Plant layer @p layer's density at grid vertex (@p i, @p j), inside the square, for a layer that grows.
    uint8_t density(size_t layer, int i, int j) const;

    /// The terrain's TerrainAsset::heightAt, for a point whose square and the ring round it the window holds.
    float heightAt(float x, float z) const;

    /// The terrain's TerrainAsset::normalAt, for a vertex whose neighbors the window holds.
    glm::vec3 normalAt(int i, int j) const;
};

} // namespace Vkm::Engine
