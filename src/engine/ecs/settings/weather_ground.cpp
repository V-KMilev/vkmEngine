#include "ecs/settings/weather_ground.h"

#include <algorithm>
#include <cmath>

#include <glm/gtc/constants.hpp>

#include "ecs/settings/weather_settings.h"

namespace Vkm::Engine {

namespace {

// The seconds in which each comes all but a third of the way to what the weather makes of it.
constexpr double WETS    = 6.0;
constexpr double DRIES   = 90.0;
constexpr double FILLS   = 45.0;
constexpr double DRAINS  = 240.0;
constexpr double WHITENS = 60.0;
constexpr double MELTS   = 180.0;
constexpr double WASHES  = 40.0;  // Snow, in a downpour.

constexpr float SOAKS = 0.15f;          // A rain this hard wets the ground whole.
constexpr float SEEN  = 1.0f / 255.0f;  // A picture shows no smaller share of anything.

float toward(float from, float to, double seconds, double rises, double sinks) {
    const double left = std::exp(-std::max(seconds, 0.0) / (to > from ? rises : sinks));
    const float rest  = static_cast<float>((from - to) * left);
    return std::abs(rest) < SEEN ? to : to + rest;
}

} // namespace

WeatherGround WeatherGround::under(const WeatherSettings& weather) {
    const float open = 1.0f - weather.snow;
    return {glm::smoothstep(0.0f, SOAKS, weather.rain), weather.rain, (1.0f - open * open) * (1.0f - weather.rain)};
}

WeatherGround WeatherGround::after(const WeatherSettings& weather, double seconds) const {
    const WeatherGround last = under(weather);
    return {
        toward(wet, last.wet, seconds, WETS, DRIES),
        toward(pools, last.pools, seconds, FILLS, DRAINS),
        toward(snow, last.snow, seconds, WHITENS, glm::mix(MELTS, WASHES, static_cast<double>(weather.rain))),
    };
}

} // namespace Vkm::Engine
