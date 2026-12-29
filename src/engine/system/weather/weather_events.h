#pragma once

#include "core/frame/weather/lightning.h"
#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

/**
 * @brief Sent once for each strike of lightning, as it flashes.
 *
 * WeatherSystem sends it while the world is played, at every end of a network game. The thunder comes later, after about the length of Lightning::Strike::from() divided by Lightning::SOUND.
 */
struct LightningEvent {
    Lightning::Strike strike;
};

/**
 * @brief Sent once as the scene's weather begins to change.
 *
 * WeatherSystem sends it while the world is played, at every end of a network game. A player who joins in the middle of a change is told of it then. None is sent for the weather that a scene begins in, nor for one that is there at once, by WeatherForecast::atOnce or without WeatherSettings::changeSeconds.
 */
struct WeatherChangeEvent {
    WeatherSettings from;  ///< The weather as it was at that moment.
    WeatherSettings to;    ///< It is there after its changeSeconds.
};

} // namespace Vkm::Engine
