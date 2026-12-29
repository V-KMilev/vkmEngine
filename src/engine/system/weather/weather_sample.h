#pragma once

#include <glm/glm.hpp>

#include "ecs/settings/weather_ground.h"
#include "system/physics/query.h"

namespace Vkm::Engine {

class Scene;

/// The weather at a place, as weatherAt() answers it.
struct WeatherSample {
    float         rain = 0.0f;             ///< How hard it rains on it (WeatherSettings::rain): 0 where something keeps the drops off.
    float         snow = 0.0f;             ///< The same of the snow that falls.
    glm::vec2     wind = glm::vec2(0.0f);  ///< World X and Z in m/s, its gusts included, as it blows in the open: no wall and no roof stops it.
    WeatherGround ground;                  ///< What the weather has left there: nothing under a roof. For the ice, ask a water (WaterSample::frozen).
};

/**
 * @brief The weather at a place: what falls on it, the wind, and what lies there.
 *
 * What has a collider keeps the rain and the snow off, along the way that the wind drives them, so a gale brings them in under the edge of a roof. The place may lie on the ground, or a hand's breadth in it.
 *
 * @param scene  Its weather is that of the moment being computed.
 * @param point  In world space.
 * @param filter Which bodies keep the weather off.
 * @return All 0 in a scene without weather.
 */
WeatherSample weatherAt(Scene& scene, const glm::vec3& point, const QueryFilter& filter = {});

} // namespace Vkm::Engine
