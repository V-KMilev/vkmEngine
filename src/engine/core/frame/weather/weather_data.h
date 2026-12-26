#pragma once

#include "core/frame/weather/clouds.h"
#include "core/frame/weather/lightning.h"
#include "core/frame/weather/rain.h"
#include "core/frame/weather/wind.h"
#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

struct WeatherCourse;

/**
 * @brief The scene's weather at the moment being computed.
 *
 * Held by the scene (Scene::state) and worked out by WeatherSystem once a tick and once a frame; never saved.
 */
struct WeatherData {
    WeatherSettings now;  ///< On its way to what is asked for (Environment::weather), or there.
    Wind            wind;
    Clouds          clouds;
    Rain            rain;
    Lightning       lightning;

    /**
     * @brief The weather that a course has at a moment.
     *
     * @param course  The change that the weather is on.
     * @param seconds On the world's clock. Before the start, a change that takes any time is still at WeatherCourse::from.
     */
    static WeatherData on(const WeatherCourse& course, double seconds);

    /// Whether the picture asks what lies open to the sky: for the rain to fall on, or for a flash to light.
    bool meetsGround() const { return rain.shows() || lightning.often > 0.0f; }
};

} // namespace Vkm::Engine
