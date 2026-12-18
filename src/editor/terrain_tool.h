#pragma once

#include <cstdint>
#include <utility>

#include "base/reflect/enum_names.h"
#include "ecs/entity.h"
#include "resource/asset/terrain_asset.h"
#include "system/terrain/terrain_brush.h"

namespace Vkm::Engine {

struct EditorCoreContext;
struct EditorState;
class Scene;

/// What a left drag over the edited terrain does.
enum class TerrainTool : uint8_t {
    None,   ///< No brush: a drag picks and moves entities.
    Raise,  ///< With Shift, lower it.
    Lower,  ///< With Shift, raise it.
    Smooth,
    Flatten,  ///< Level to the height where the stroke began, or to TerrainToolSettings::height.
    Paint,
    Plants,  ///< Grow a plant layer. With Shift, thin it.
    Count
};

/// The terrain brush as the Terrain window sets it.
struct TerrainToolSettings {
    TerrainTool tool        = TerrainTool::None;
    float       radius      = 4.0f;   ///< In meters.
    float       strength    = 0.5f;   ///< How fast a held brush works, from 0 to 1.
    float       hardness    = 0.3f;   ///< As TerrainBrush::Dab::hardness.
    uint32_t    layer       = 0;      ///< For Paint.
    uint32_t    foliage     = 0;      ///< The plant layer, for Plants.
    bool        fixedHeight = false;  ///< Flatten levels to `height`.
    float       height      = 0.0f;   ///< In the terrain's local meters.
};

/**
 * @brief The radii that the brush can have on @p terrain: from a step of its grid, because a smaller one can miss every vertex, to half its size.
 *
 * @param terrain The terrain.
 * @return The least and the greatest, in meters.
 */
std::pair<float, float> brushRadii(const TerrainAsset& terrain);

/**
 * @brief The terrain the brush edits.
 *
 * @param ec The frame.
 * @return The entity, or null when it is gone or has no Terrain or Transform.
 */
EntityId terrainToolTarget(const EditorCoreContext& ec);

/**
 * @brief Whether a left drag would brush, and not move or pick an entity.
 *
 * @param ec The frame.
 * @return True when the Terrain window shows with a tool picked, the game does not have the viewport, and the terrain still has its asset.
 */
bool terrainToolApplies(const EditorCoreContext& ec);

/**
 * @brief What the left button does with @p tool, and what Shift or Ctrl changes.
 *
 * @param tool Any tool.
 * @return A short hint. Empty for None.
 */
const char* terrainToolHint(TerrainTool tool);

/**
 * @brief When the selection changes to a terrain, make it the one the brush edits. Call it every frame.
 *
 * @param state Holds the selection and the brush's terrain.
 * @param scene The scene that the selection is in.
 */
void followTerrainSelection(EditorState& state, const Scene& scene);

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::TerrainTool, "None", "Raise", "Lower", "Smooth", "Flatten", "Paint", "Plants")
