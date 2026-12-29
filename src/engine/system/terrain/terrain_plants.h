#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "resource/asset/terrain_asset.h"

namespace Vkm::Engine {

struct TerrainWindow;

/**
 * @brief Where a terrain's plants stand: each grid square grows as many of a layer's plants as the density painted at its corners asks, placed, turned and sized by a hash of the square and the layer's seed.
 *
 * A function of the asset alone, so every end of a networked game and every load grows the same plants, and a stroke moves only those where it painted.
 */
namespace TerrainPlants {

inline constexpr size_t MAX_PLANT_DRAWS = 32768;  ///< The most draws all terrains' plants make together, a part of a plant each, give or take a square's chance at a fraction of a plant. Past it every square's ask is thinned alike (shareOf). It bounds what the plants' space is made for (TerrainPlantSpace::expect).

/// One plant: which layer, and where in the terrain it stands.
struct Plant {
    uint32_t  layer = 0;    ///< Index into TerrainAsset::foliage.
    glm::mat4 local{1.0f};  ///< Its place in the terrain: standing on the surface, turned and sized.
};

/**
 * @brief The plants grid squares @p i0 .. @p i1 by @p j0 .. @p j1 grow, ends excluded, layer by layer and row by row.
 *
 * @param window    The terrain about the squares (TerrainWindow).
 * @param share     The share of each square's ask it grows (shareOf).
 * @param i0        First column of squares.
 * @param i1        Past the last.
 * @param j0        First row.
 * @param j1        Past the last.
 * @param[out] out  Appended with them.
 */
void grow(
    const TerrainWindow& window,
    float share,
    uint32_t i0,
    uint32_t i1,
    uint32_t j0,
    uint32_t j1,
    std::vector<Plant>& out
);

/// Whether plant layer @p layer of @p terrain grows any plant: its density covers the grid, and it has parts and plants a square meter.
bool grows(const TerrainAsset& terrain, size_t layer);

inline constexpr uint32_t FULL_SQUARE = 4 * 255;  ///< What paintIn counts of a square painted full at every corner.

/**
 * @brief The density plant layer @p layer paints over grid squares @p i0 .. @p i1 by @p j0 .. @p j1, ends excluded: each square's four corners summed.
 *
 * Their ask is this over FULL_SQUARE, times fullDraws.
 *
 * @param terrain The terrain: its plant layers and their density maps.
 * @param layer   Index into TerrainAsset::foliage.
 * @param i0      First column of squares.
 * @param i1      Past the last.
 * @param j0      First row.
 * @param j1      Past the last.
 * @return Their sum; zero for a layer with no density map.
 */
uint64_t paintIn(const TerrainAsset& terrain, size_t layer, uint32_t i0, uint32_t i1, uint32_t j0, uint32_t j1);

/**
 * @brief The draws a grid square painted full asks of plant layer @p layer: its plants a square, a part of a plant each.
 *
 * @param terrain The terrain: its grid's spacing and its plant layers.
 * @param layer   Index into TerrainAsset::foliage.
 * @return Zero or more; zero for a layer that grows nothing.
 */
double fullDraws(const TerrainAsset& terrain, size_t layer);

/**
 * @brief The share of each square's ask the terrains grow when their squares ask @p expected draws in all: all of it, or past MAX_PLANT_DRAWS the share that brings them to it.
 *
 * @param expected The draws every terrain's squares ask.
 * @return In (0, 1]; 0 where the ask is not finite.
 */
float shareOf(double expected);

/**
 * @brief A key of how a foliage layer places its plants over a density: everything grow reads of the layer but its density's values.
 *
 * @param layer The foliage layer. Its density's values are left out: the caller keys them apart.
 * @param seed  A key to continue: another layer's, or how many there are.
 * @return The same for layers that scatter alike over the same density.
 */
uint64_t scatterKey(const TerrainFoliage& layer, uint64_t seed);

} // namespace TerrainPlants

} // namespace Vkm::Engine
