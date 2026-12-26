#include "ecs/settings/weather_settings.h"

#include <cmath>

namespace Vkm::Engine {

glm::vec2 WeatherSettings::windVelocity() const {
    const float angle = glm::radians(windDirection);
    return windSpeed * glm::vec2(std::sin(angle), std::cos(angle));
}

WeatherSettings WeatherSettings::mix(const WeatherSettings& from, const WeatherSettings& to, float share) {
    const glm::vec2 velocity = glm::mix(from.windVelocity(), to.windVelocity(), share);

    WeatherSettings mixed = to;
    mixed.windSpeed = glm::length(velocity);
    // Still air keeps the direction it is turning to.
    if (mixed.windSpeed > 0.0f) mixed.windDirection = glm::degrees(std::atan2(velocity.x, velocity.y));
    mixed.gusts     = between(from.gusts, to.gusts, share);
    mixed.clouds    = between(from.clouds, to.clouds, share);
    mixed.rain      = between(from.rain, to.rain, share);
    mixed.snow      = between(from.snow, to.snow, share);
    mixed.lightning = between(from.lightning, to.lightning, share);
    return mixed;
}

} // namespace Vkm::Engine
