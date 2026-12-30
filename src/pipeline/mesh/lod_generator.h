#pragma once

#include <cstdint>
#include <vector>

#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief Make the levels of detail of a mesh, in GPU order.
 *
 * Each is drawn from the distance at which its error spans one pixel (MeshAsset::drawnFrom), and never from nearer than the one before it.
 *
 * @param source The full mesh.
 * @param shares For each level the share of the triangles of @p source to keep, above 0 and below 1.
 * @return A level for each share. One that is hardly coarser than what is drawn before it is never drawn itself.
 */
std::vector<MeshAsset> makeLevels(const MeshAsset& source, const std::vector<float>& shares);

/**
 * @brief Give a mesh another number of levels of detail, for every place that draws it.
 *
 * The number is kept in the `.import` of the mesh's file, from which the cook makes the levels. Their loads begin here, and the pool cooks them.
 *
 * @param resources The manager that holds @p mesh and gets the levels.
 * @param mesh      A full mesh of a model file of the project.
 * @param count     The number of levels. Those that the file lists stay, and each new one keeps a share of the triangles of the one before it. When the file cannot be written, which is reported, the mesh keeps the levels that it has.
 */
void setLevelCount(ResourceManager& resources, MeshHandle mesh, uint32_t count);

} // namespace Vkm::Engine
