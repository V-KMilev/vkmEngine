#include "core/frame/weather/weather_data.h"

#include <algorithm>

#include "ecs/settings/weather_course.h"

namespace Vkm::Engine {

namespace {

// How far off a downpour and a blizzard take all but a third of a thing away, in meters.
constexpr float RAIN_REACH = 550.0f;
constexpr float SNOW_REACH = 220.0f;

constexpr float CLOSED = 0.15f;  // What falls as hard as this falls from a closed cover.

// How much of the sky the clouds take, for what falls to come from them.
float coverOf(const WeatherSettings& weather) {
    const float open = 1.0f - std::min((weather.rain + weather.snow) / CLOSED, 1.0f);
    return std::max(weather.clouds, 1.0f - open * open);
}

// A change that begins and ends gently.
struct Glide {
    double share;  // How far it has come.
    double sum;    // Its share summed over the seconds so far: for how long the new has been there.
};

Glide glide(double past, double lasts) {
    const double on = past < lasts ? std::max(past, 0.0) / lasts : 1.0;
    return {on * on * (3.0 - 2.0 * on), lasts * on * on * on * (1.0 - 0.5 * on) + std::max(past - lasts, 0.0)};
}

// Exactly what the two are where they are alike.
float between(double from, double to, double share) {
    return static_cast<float>(from + (to - from) * share);
}

} // namespace

WeatherData WeatherData::on(const WeatherCourse& course, double seconds) {
    const auto& [from, to, start, travel, ground] = course;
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
    data.ground        = ground.after(to, under);
    data.clouds.cover  = coverOf(data.now);
    data.clouds.travel = static_cast<double>(Clouds::ALOFT) * data.wind.travel + seconds * Clouds::ALWAYS;
    data.lightning     = Lightning::at(data.now.lightning, seconds);
    return data;
}

float WeatherData::haze() const {
    return now.rain / RAIN_REACH + now.snow / SNOW_REACH;
}

} // namespace Vkm::Engine
