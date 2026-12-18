#pragma once

#include <cstdint>
#include <vector>

#include "base/math/aabb.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "system/render/editor_render_hooks.h"

namespace Vkm::Engine {

class ResourceManager;

/// A shape that a material can be previewed on.
enum class PreviewShape : uint8_t {
    Sphere,
    Cube,
    Plane,
    Count
};

inline constexpr float SPHERE_FRAMED = 0.70f;  ///< The distance of a material's sphere, in framed distances. A sphere does not fill the corners of its box.

/**
 * @brief The engine's mesh for @p shape, read on the first call for an asset graph.
 *
 * @param resources Keeps the mesh, as a hidden asset.
 * @param shape     Not Count.
 * @return The shared mesh, or an invalid handle after logging why.
 */
MeshHandle previewMesh(ResourceManager& resources, PreviewShape shape);

/**
 * @brief The material for a mesh whose own is not known (EngineDefaults::Preview::CLAY).
 *
 * @param resources Keeps the material, as a hidden asset.
 * @return The shared material.
 */
MaterialHandle neutralPreviewMaterial(ResourceManager& resources);

/**
 * @brief The material of the bones in a skeleton's picture (EngineDefaults::Preview::BONE).
 *
 * @param resources Keeps the material, as a hidden asset.
 * @return The shared material.
 */
MaterialHandle bonePreviewMaterial(ResourceManager& resources);

/**
 * @brief The box around all of @p draws, in the preview's space.
 *
 * @param resources Holds the meshes.
 * @param draws     What a preview shows.
 * @return The box. Empty when no draw has a loaded mesh with bounds.
 */
Math::AABB previewBox(const ResourceManager& resources, const std::vector<PreviewDraw>& draws);

} // namespace Vkm::Engine
