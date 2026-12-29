#include "frame/light/gl_shadow_shape.h"

#include <algorithm>

#include <glm/gtc/constants.hpp>

#include "system/render/data/light_data.h"

namespace Vkm::Engine {

namespace {

constexpr float SPOT_MAP_MARGIN = 1.1f;                  ///< A spot's map is drawn this much wider than its cone, so a filter disk at the cone's edge stays on it.
const float     SPOT_MAP_WIDEST = glm::radians(170.0f);  ///< The widest a spot's one map is drawn: wider, a perspective map degenerates.

} // namespace

bool spotCastsThroughCube(const LightData& light) {
    return light.type == LightType::Spot && 2.0f * light.outerConeAngle * SPOT_MAP_MARGIN > SPOT_MAP_WIDEST;
}

bool castsThroughCube(const LightData& light) {
    return light.type == LightType::Point || spotCastsThroughCube(light);
}

float shadowRange(const LightData& light) {
    return std::max(light.radius, 2.0f * SHADOW_NEAR);
}

float spotMapFov(const LightData& light) {
    return glm::clamp(2.0f * light.outerConeAngle * SPOT_MAP_MARGIN, glm::radians(1.0f), SPOT_MAP_WIDEST);
}

} // namespace Vkm::Engine
