#pragma once

#include "core/frame/weather/clouds.h"
#include "core/frame/weather/rain.h"
#include "core/frame/weather/wind.h"
#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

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
};

} // namespace Vkm::Engine
