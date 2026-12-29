#pragma once

#include "ecs/component/light/light.h"

namespace Vkm::Engine {

struct LightData;

inline constexpr float SHADOW_NEAR = 0.1f;  ///< Meters from a spot or a point light to the near plane of its maps, live or baked.

inline constexpr float SHADOW_RIM = 2.0f + Light::SHADOW_NORMAL_BIAS;  ///< Texels read past a point for its shadow: the 3x3 filter's and the normal offset.

/**
 * @brief Whether @p light is a spot whose cone, with the margin, is wider than one map holds.
 *
 * Such a spot casts through a cube.
 *
 * @param light A light of the frame.
 * @return True for a spot too wide for one map.
 */
bool spotCastsThroughCube(const LightData& light);

/**
 * @brief Whether @p light's shadow is drawn into a cube: a point light, or a spot too wide for one map.
 *
 * @param light A light of the frame.
 * @return True for a light whose shadow takes a cube.
 */
bool castsThroughCube(const LightData& light);

/// The far plane of the maps of @p light, a spot or a point light, live or baked: its radius, in meters, held past SHADOW_NEAR.
float shadowRange(const LightData& light);

/**
 * @brief The field of view of the one map of spot @p light: its cone with the margin.
 *
 * @param light A spot of the frame that does not cast through a cube.
 * @return Radians, above zero and at most SPOT_MAP_WIDEST (gl_shadow_shape.cpp).
 */
float spotMapFov(const LightData& light);

} // namespace Vkm::Engine
