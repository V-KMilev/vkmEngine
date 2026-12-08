#pragma once

#include <cstddef>
#include <string>

#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

/**
 * @brief A coarser level of a mesh, and how far it is from the original.
 */
struct Decimation {
    MeshAsset mesh;          ///< The level, with its own bounds and no name. It has the material and the chart name (MeshAsset::chartsOf) of its source. Empty when the source was not decimated.
    float     error = 0.0f;  ///< How far the level's surface is from the source's, in the source's units. Weighted normals count too.
};

/**
 * @brief Simplify a mesh to about @p ratio of its triangles, for a coarser LOD level.
 *
 * The vertices that remain are vertices of @p src, unchanged, so a level stays within the bounds of @p src and can use its lightmap.
 *
 * The level depends on the surface of @p src, and not on the order of its vertices and triangles.
 *
 * It stops at MAX_LEVEL_DEVIATION, so a level can have more triangles than @p ratio asks for.
 *
 * @param src   The mesh to simplify.
 * @param ratio The share of the triangles of @p src to aim for, above 0 and below 1.
 * @return The level. Empty when @p src was not decimated, because it is skinned or malformed, the ratio is out of range, or nothing could be removed.
 */
Decimation decimateMesh(const MeshAsset& src, float ratio);

} // namespace Vkm::Engine
