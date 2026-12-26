#pragma once

#include <glm/glm.hpp>

#include "core/frame/weather/weather_data.h"
#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

/**
 * @brief One change of the weather: what it was, what it becomes, and when that began.
 *
 * The weather at any moment follows from it and the world's clock alone. So a tick that runs again finds the same weather, and so does every computer with the same course.
 */
struct WeatherCourse {
    WeatherSettings from;
    WeatherSettings to;
    double          start  = 0.0;              ///< On the world's clock, in seconds.
    glm::dvec2      travel = glm::dvec2(0.0);  ///< Wind::travel at the start.
    Rain::Ground    ground;                    ///< At the start.

    /**
     * @brief The weather at a moment.
     *
     * @param seconds On the world's clock. Before the start, the weather is `from`.
     */
    WeatherData at(double seconds) const;
};

} // namespace Vkm::Engine
