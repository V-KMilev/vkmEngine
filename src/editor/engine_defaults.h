#pragma once

#include <filesystem>
#include <string>

#include "resource/handle.h"

namespace Vkm::Engine {

class ResourceManager;

/**
 * @brief The engine's default assets that a scene may name.
 *
 * Each is copied into the project when a scene first uses it (docs/pipeline/importing.md, "The engine's own files").
 */
namespace EngineDefaults {

inline constexpr const char* MATERIAL   = "assets/materials/default.material";  ///< White, for the shapes that Create makes and for a new terrain.
inline constexpr const char* SCENE      = "assets/scenes/default.json";         ///< A camera, a sun and a cube. It also stands in for an entry scene that does not load.
inline constexpr const char* WATER_LOOK = "assets/materials/water.material";    ///< Copied for each Water that Create makes. No scene names the original.
inline constexpr const char* SEA_LOOK   = "assets/materials/sea.material";      ///< Copied for each Sea that Create makes. No scene names the original.

/// The ready-made effects of Create, each a prefab beside the pictures, the sounds and the models that it names.
namespace Effects {

inline constexpr const char* CAMPFIRE  = "assets/effects/campfire.json";
inline constexpr const char* TORCH     = "assets/effects/torch.json";
inline constexpr const char* SMOKE     = "assets/effects/smoke.json";
inline constexpr const char* EXPLOSION = "assets/effects/explosion.json";  ///< Plays once and removes itself.

} // namespace Effects

/**
 * @brief The materials that previews are drawn with.
 *
 * No scene names them.
 */
namespace Preview {

inline constexpr const char* CLAY = "assets/engine/editor/clay.material";  ///< A matte gray, for a mesh whose material is not known.
inline constexpr const char* BONE = "assets/engine/editor/bone.material";  ///< For a skeleton's figure.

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
 * @brief Copy one of the engine's effects into the project's `prefabs/effects/`, and every file that it names to the same path as in the engine.
 *
 * A prefab that the project already has there is left alone.
 *
 * @param file One of Effects.
 * @return The prefab's path in the project. When a file could not be copied, the log says why and the prefab is not there.
 */
std::string effect(const std::string& file);

/**
 * @brief Copy every file that the default scene names into the project.
 *
 * @return The scene's file in the engine's folder, or empty after logging why.
 */
std::filesystem::path scene();

} // namespace EngineDefaults

} // namespace Vkm::Engine
