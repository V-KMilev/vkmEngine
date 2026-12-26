#include "core/frame/weather/weather_data.h"

#include <algorithm>

#include "ecs/settings/weather_course.h"

namespace Vkm::Engine {

WeatherData WeatherData::on(const WeatherCourse& course, double seconds) {
    const auto& [from, to, start, travel, wet, pools] = course;
    const double past  = std::max(seconds - start, 0.0);
    const double lasts = from != to ? std::max(static_cast<double>(to.changeSeconds), 0.0) : 0.0;
    const float oldCover = coverOf(from);
    const float newCover = coverOf(to);
    const glm::dvec2 oldWind(from.windVelocity());
    const glm::dvec2 newWind(to.windVelocity());

    // The clouds close before it falls, and it stops falling before they open.
    const bool inTurn  = oldCover != newCover && from.rain + from.snow + to.rain + to.snow > 0.0f;
    const double each  = inTurn ? 0.5 * lasts : lasts;
    const Glide whole  = glide(past, lasts);
    const Glide first  = glide(past, each);
    const Glide second = glide(past - (lasts - each), each);
    const Glide& sky   = newCover > oldCover ? first : second;
    const Glide& fall  = newCover > oldCover ? second : first;

    WeatherData data;
    data.seconds = seconds;
    data.now     = to;
    if (past < lasts) {
        data.now = WeatherSettings::mix(from, to, static_cast<float>(whole.share));
        // The whole cover, whatever brings it, so that a change which turns back begins from the sky that is there.
        data.now.clouds = between(oldCover, newCover, sky.share);
        data.now.rain   = between(from.rain, to.rain, fall.share);
        data.now.snow   = between(from.snow, to.snow, fall.share);
    }
    data.wind.velocity = data.now.windVelocity();
    data.wind.gusts    = data.now.gusts;
    data.wind.travel   = travel + before * (during - eased) + after * under;
    data.rain.fall     = data.now.rain;
    data.rain.ground   = Rain::Ground{wet, pools}.after(to.rain, under);
    data.clouds.cover  = std::max(data.now.clouds, Rain::gathers(data.now.rain));
    data.clouds.travel = static_cast<double>(Clouds::ALOFT) * data.wind.travel + seconds * Clouds::ALWAYS;
    data.lightning     = Lightning::at(data.now.lightning, seconds);
    return data;
}

} // namespace Vkm::Engine
