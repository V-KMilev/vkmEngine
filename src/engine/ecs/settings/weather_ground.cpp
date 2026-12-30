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
constexpr double DEEPENS = 90.0;
constexpr double MELTS   = 180.0;
constexpr double WASHES  = 40.0;  // Snow, in a downpour.
constexpr double FREEZES = 120.0;
constexpr double THAWS   = 180.0;

constexpr float SOAKS = static_cast<float>(WETS / DRIES);  // A rain this hard wets the ground whole: it brings as much as dries off in the same time.
constexpr float WHOLE = 0.02f;                             // Snow this deep leaves nothing bare, in meters.
constexpr float SEEN  = 1.0f / 255.0f;                     // A picture shows no smaller share of anything, nor a depth of so many meters.

float toward(float from, float to, double seconds, double rises, double sinks) {
    const double left = std::exp(-std::max(seconds, 0.0) / (to > from ? rises : sinks));
    const float rest  = static_cast<float>((from - to) * left);
    return std::abs(rest) < SEEN ? to : to + rest;
}

} // namespace

WeatherGround WeatherGround::under(const WeatherSettings& weather) {
    const float open  = 1.0f - weather.snow;
    const float white = std::max(1.0f - open * open, glm::smoothstep(0.0f, WHOLE, weather.snowDepth));
    const float keeps = 1.0f - weather.rain;
    return {glm::smoothstep(0.0f, SOAKS, weather.rain), weather.rain, keeps * white, keeps * weather.snowDepth, weather.ice};
}

WeatherGround WeatherGround::after(const WeatherSettings& weather, double seconds) const {
    const WeatherGround last = under(weather);
    const double melts = glm::mix(MELTS, WASHES, static_cast<double>(weather.rain));
    return {
        toward(wet, last.wet, seconds, WETS, DRIES),
        toward(pools, last.pools, seconds, FILLS, DRAINS),
        toward(snow, last.snow, seconds, WHITENS, melts),
        toward(deep, last.deep, seconds, DEEPENS, melts),
        toward(ice, last.ice, seconds, FREEZES, THAWS),
    };
}

} // namespace Vkm::Engine
