#pragma once

#include <functional>
#include <string>
#include <vector>

#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

class ResourceManager;
class Scene;

/**
 * @brief Called as a mesh is unwrapped.
 *
 * To answer false ends the unwrap.
 */
using UnwrapProgress = std::function<bool()>;

/**
 * @brief Give a mesh its lightmap coordinates (MeshAsset::lightmapUVs), with xatlas.
 *
 * Without them a mesh is lit live.
 *
 * The charts are packed for a lightmap of about MeshAsset::LIGHTMAP_PACK_TEXELS on each side, with MeshAsset::LIGHTMAP_PACK_PADDING texels between them. A vertex on a seam becomes two.
 *
 * @param mesh     The mesh, which is changed in place. It stays as it was when the unwrap fails or is ended.
 * @param name     Its name, for the log and as the name of the charts (MeshAsset::chartsOf). A mesh that is still being built has no name of its own.
 * @param progress Called on this thread, at least once for every ten thousand triangles. Empty unwraps to the end.
 * @return Whether the mesh has its coordinates now. False for a mesh that is skinned, malformed or without any surface, or that xatlas refuses, which is logged.
 */
bool unwrapLightmap(MeshAsset& mesh, const std::string& name, const UnwrapProgress& progress = {});

/**
 * @brief The meshes of a world that baked light would fall on and that have no lightmap coordinates yet: those of fixed, opaque entities and of the plants of a terrain.
 *
 * @param scene     The world.
 * @param resources Its assets. A mesh that is still being read is left out.
 * @return The names of the full meshes, sorted.
 */
std::vector<std::string> meshesToUnwrap(const Scene& scene, const ResourceManager& resources);

} // namespace Vkm::Engine
