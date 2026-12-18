#pragma once

#include <cstdint>
#include <vector>

#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "core/frame/terrain_frame.h"

namespace Vkm::Engine {

struct TerrainWindow;

/**
 * @brief How a terrain is cut into meshes: square chunks, each at levels that take every vertex, then every second, fourth and eighth, for the cull to pick by distance.
 *
 * Each level hangs a skirt from each rim it shares with another chunk, so the gap between neighbors at different levels shows the skirt, not the sky. A vertex's lightmap coordinates are its place in the chunk's grid, the same at every level. Its uv is the center of its texel in the weight map, which has a texel a grid vertex.
 */
namespace TerrainChunks {

/**
 * @brief How many chunks a terrain is cut into along a side.
 *
 * @param resolution Its grid vertices a side, a valid one (TerrainAsset::validResolution).
 * @return (resolution - 1) / CELLS.
 */
uint32_t perSide(uint32_t resolution);

/**
 * @brief Chunk @p cx, @p cz of a terrain at @p level, in the terrain's local space.
 *
 * Each grid square is two triangles split along its diagonal from (i, j) to (i + 1, j + 1), as TerrainAsset::heightAt reads them; a coarser level's square is the same over its larger span.
 *
 * @param window The terrain about the chunk (TerrainWindow); only its heights are read.
 * @param cx     Along X, below perSide().
 * @param cz     Along Z, below perSide().
 * @param level  Below LEVELS.
 * @return The mesh, its bounds set, its skirts among them.
 */
MeshAsset build(const TerrainWindow& window, uint32_t cx, uint32_t cz, uint32_t level);

/**
 * @brief A terrain's layer weights as the map its material reads, a texel a grid vertex.
 *
 * @param resolution The terrain's grid vertices a side.
 * @param weights    Its weights (TerrainAsset::weights), row by row.
 * @return The map, resolution texels a side.
 */
TextureAsset weightMap(uint32_t resolution, std::vector<uint8_t> weights);

/**
 * @brief The layered material @p terrain's chunks are drawn in: its layers, each tiled as the terrain says, blended by @p weights.
 *
 * @param terrain Its layers and their tiling.
 * @param weights Its weightMap(), as the frame holds it.
 * @return The material.
 */
MaterialAsset material(const TerrainAsset& terrain, TextureHandle weights);

} // namespace TerrainChunks

} // namespace Vkm::Engine
