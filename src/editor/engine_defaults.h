#pragma once

#include <filesystem>
#include <string>

#include "resource/handle.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief The engine's default assets that a scene may name. Each is copied into the project when a scene first uses it (docs/pipeline/importing.md, "The engine's own files").
 */
namespace EngineDefaults {

inline constexpr const char* MATERIAL   = "assets/materials/default.material";  ///< White, for the shapes that Create makes and for a new terrain.
inline constexpr const char* SCENE      = "assets/scenes/default.json";         ///< A camera, a sun and a cube. It also stands in for an entry scene that does not load.
inline constexpr const char* WATER_LOOK = "assets/materials/water.material";    ///< Copied for each Water that Create makes. No scene names the original.
inline constexpr const char* SEA_LOOK   = "assets/materials/sea.material";      ///< Copied for each Sea that Create makes. No scene names the original.

/// The engine's shapes. Each is a model file with one mesh, named AssetName::mesh(file, 0).
namespace Shapes {

inline constexpr const char* CUBE     = "assets/meshes/cube.glb";
inline constexpr const char* SPHERE   = "assets/meshes/sphere.glb";
inline constexpr const char* PLANE    = "assets/meshes/plane.glb";
inline constexpr const char* CONE     = "assets/meshes/cone.glb";
inline constexpr const char* PYRAMID  = "assets/meshes/pyramid.glb";
inline constexpr const char* TRIANGLE = "assets/meshes/triangle.glb";
inline constexpr const char* CYLINDER = "assets/meshes/cylinder.glb";
inline constexpr const char* POOL     = "assets/meshes/pool.glb";  ///< The surface of a still pool. Water's Flow runs along its +U.

} // namespace Shapes

/// The materials that previews are drawn with. No scene names them.
namespace Preview {

inline constexpr const char* CLAY = "assets/editor/clay.material";  ///< A matte gray, for a mesh whose material is not known.
inline constexpr const char* BONE = "assets/editor/bone.material";  ///< For a skeleton's figure.

} // namespace Preview

/**
 * @brief Load the default asset @p name from the project, copying the engine's file there if the project has none at that path.
 *
 * @tparam Asset MeshAsset or MaterialAsset.
 * @param name      The asset's name, the same in both folders.
 * @param resources The graph to load into.
 * @return The asset, read whole, or an invalid handle after logging why.
 */
template<typename Asset>
Handle<Asset> load(const std::string& name, ResourceManager& resources);

/**
 * @brief Copy every file that the default scene names into the project.
 *
 * @return The scene's file in the engine's folder, or empty after logging why.
 */
std::filesystem::path scene();

} // namespace EngineDefaults

} // namespace Vkm::Engine
