#pragma once

#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

/**
 * @brief Put the triangles and vertices of a mesh in the order that a GPU draws fastest.
 *
 * A vertex that nothing uses is removed. A mesh with a fault is left as it is (findMeshFault).
 *
 * @param mesh The mesh, which is changed.
 */
void optimizeMeshForGpu(MeshAsset& mesh);

} // namespace Vkm::Engine
