#pragma once

#include "core/frame/weather/clouds.h"
#include "core/frame/weather/lightning.h"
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
    Lightning       lightning;

    /// Whether the picture asks what lies open to the sky: for the rain to fall on, or for a flash to light.
    bool meetsGround() const { return rain.shows() || lightning.often > 0.0f; }
};

} // namespace Vkm::Engine
