#pragma once

#include <cstdint>
#include <vector>

#include "ecs/component/render/lod.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief Make coarser levels of @p source by decimation, for the LOD of an entity that draws it.
 *
 * Each level is named as a part of the source, `<source>:lod<n>`. The levels that the `.import` of the source's file lists come first and are made as it lists them, because other entities may name them. The share of triangles that each new one keeps is added to that list at once, from which the cook makes the same levels. When the list cannot be written, reportError() says so, and the levels last this session only.
 *
 * Each level starts at the distance where its error covers about one pixel, in an image 1080 lines high with a field of view of 60 degrees. The error is in the units of the mesh, so LOD::bias must make up for a scaled entity or a higher image.
 *
 * @param resources   The manager that holds @p source and gets the new meshes.
 * @param source      The mesh to make the levels from, which is the nearest level.
 * @param extraLevels The most levels to make below the source. One that is hardly coarser than the one before it is dropped.
 * @return The levels, near to far. None when @p source is null, has no triangles, or cannot be simplified.
 */
std::vector<LODLevel> generateLOD(ResourceManager& resources, MeshHandle source, uint32_t extraLevels);

} // namespace Vkm::Engine
