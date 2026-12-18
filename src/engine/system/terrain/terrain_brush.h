#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "resource/asset/terrain_asset.h"

namespace Vkm::Engine {

/**
 * @brief The edits a brush makes to a terrain, one dab at a time: raise, smooth and flatten its heights, paint a layer's share, and grow or thin a plant layer.
 *
 * Each changes the asset in place and returns the grid vertices it touched, for the caller to commit with it (ResourceManager::commit), so TerrainSystem remakes only what they changed.
 */
namespace TerrainBrush {

/// One application of a brush: where, how wide, how much.
struct Dab {
    glm::vec2 center{0.0f};     ///< Local meters along X and Z.
    float     radius   = 4.0f;  ///< Meters.
    float     strength = 1.0f;  ///< The share of the full effect, 0 to 1.
    float     hardness = 0.3f;  ///< The share of the radius with the full effect: 0 fades from the center, 1 is a flat disc.
};

/**
 * @brief How much of a dab's effect reaches @p distance from its center.
 *
 * @param dab      The dab: its radius and hardness.
 * @param distance Meters from its center.
 * @return 1 within its hard core, falling smoothly to 0 at its radius.
 */
float falloff(const Dab& dab, float distance);

/**
 * @brief Where a ray first meets @p terrain's surface, over its grid.
 *
 * Marched a half grid step at a time, so a ray grazing a thinner ridge may pass it.
 *
 * @param terrain   The terrain, read in its own frame, as @p origin is; one with no valid grid is never met.
 * @param origin    Local meters.
 * @param direction Unit, local.
 * @param range     Meters along it to look.
 * @param[out] t    Meters along it to the surface; untouched on false.
 * @return False when it meets none within @p range.
 */
bool hit(
    const TerrainAsset& terrain,
    const glm::vec3& origin,
    const glm::vec3& direction,
    float range,
    float& t
);

/**
 * @brief Raises the heights under @p dab, @p meters at its center; negative lowers.
 *
 * @param terrain Left as it is without a valid grid.
 * @param dab     Where.
 * @param meters  How far its center moves.
 * @return The grid vertices it touched.
 */
GridRegion raise(TerrainAsset& terrain, const Dab& dab, float meters);

/**
 * @brief Pulls each height under @p dab toward its neighbors' mean.
 *
 * @param terrain Left as it is without a valid grid.
 * @param dab     Where; its strength is the share of the way each height moves.
 * @return The grid vertices it touched.
 */
GridRegion smooth(TerrainAsset& terrain, const Dab& dab);

/**
 * @brief Pulls each height under @p dab toward @p height.
 *
 * @param terrain Left as it is without a valid grid.
 * @param dab     Where; its strength is the share of the way each height moves.
 * @param height  In local meters.
 * @return The grid vertices it touched.
 */
GridRegion flatten(TerrainAsset& terrain, const Dab& dab, float height);

/**
 * @brief Moves each vertex's layer shares under @p dab toward all of @p layer.
 *
 * The shares still add up to 255 after.
 *
 * @param terrain Left as it is without a valid grid.
 * @param dab     Where; its strength is the share of the way each vertex moves.
 * @param layer   Below MaterialAsset::MAX_LAYERS.
 * @return The grid vertices it touched.
 */
GridRegion paint(TerrainAsset& terrain, const Dab& dab, uint32_t layer);

/**
 * @brief Moves the density of plant layer @p foliage under @p dab toward @p target.
 *
 * Gives the layer a density map first if it has none.
 *
 * @param terrain Left as it is without a valid grid.
 * @param dab     Where; its strength is the share of the way each vertex moves.
 * @param foliage Below terrain.foliage.size().
 * @param target  0 thins it out, 1 grows it full.
 * @return The grid vertices it touched.
 */
GridRegion grow(TerrainAsset& terrain, const Dab& dab, uint32_t foliage, float target);

} // namespace TerrainBrush

} // namespace Vkm::Engine
