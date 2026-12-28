#include "core/frame/weather/weather_data.h"

#include <algorithm>
#include <cmath>

#include "ecs/settings/weather_course.h"

namespace Vkm::Engine {

namespace {

// How far one sees, in meters: in the thickest fog, and in the hardest rain and snow, as they sink in still air and as the hardest wind drives them.
constexpr float FOG_SIGHT         = 15.0f;
constexpr float RAIN_SIGHT        = 250.0f;
constexpr float RAIN_SIGHT_DRIVEN = 80.0f;
constexpr float SNOW_SIGHT        = 150.0f;
constexpr float SNOW_SIGHT_DRIVEN = 21.0f;
constexpr float BLOWN_SIGHT       = 6.0f;  // Along the ground, through the snow, or in the thickest fog the dust, that such a wind lifts off it.
constexpr float SPRAY_SIGHT       = 25.0f;

constexpr float LIFTS = 6.0f;   // The wind that begins to lift loose snow, in m/s (Li and Pomeroy 1997).

constexpr float CLOSED = 0.15f;  // What falls as hard as this falls from a closed cover.

// A thing is out of sight where the air has taken all but a fiftieth of it (Koschmieder 1924).
float extinctionOver(float sight) {
    return 3.912f / sight;
}

constexpr float STORM_DARK = 0.55f;  // How much darker the clouds of a downpour are than those that hold no rain.

// How much of the sky the clouds take, for what falls to come from them.
float coverOf(const WeatherSettings& weather) {
    const float open = 1.0f - std::min((weather.rain + weather.snow) / CLOSED, 1.0f);
    // No sun comes through a thick fog. One that lies low takes as much of it as a thinner one of the usual height.
    const float fog = weather.fog * std::cbrt(weather.fogFalloff / WeatherSettings{}.fogFalloff);
    return std::max({weather.clouds, 1.0f - open * open, glm::smoothstep(0.2f, 0.6f, fog)});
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
    data.wind.travel   = travel + oldWind * (past - whole.sum) + newWind * whole.sum;
    data.ground        = ground.after(to, fall.sum);
    data.clouds.dark   = STORM_DARK * data.now.rain * data.now.rain;
    data.clouds.cover  = coverOf(data.now);
    data.clouds.travel = static_cast<double>(Clouds::ALOFT) * data.wind.travel + seconds * Clouds::ALWAYS;
    data.lightning     = Lightning::at(data.now.lightning, seconds);
    return data;
}

WeatherData::Haze WeatherData::haze() const {
    const float driven = wind.strength();
    const float lifted = glm::smoothstep(LIFTS, Wind::HARDEST, glm::length(wind.velocity));
    const float thick  = now.fog * now.fog * now.fog;

    Haze haze;
    haze.falling = now.rain * now.rain * glm::mix(extinctionOver(RAIN_SIGHT), extinctionOver(RAIN_SIGHT_DRIVEN), driven)
        + now.snow * now.snow * glm::mix(extinctionOver(SNOW_SIGHT), extinctionOver(SNOW_SIGHT_DRIVEN), driven);
    haze.fog     = thick * extinctionOver(FOG_SIGHT);
    haze.blown   = lifted * std::max(ground.snow * extinctionOver(BLOWN_SIGHT), now.rain * extinctionOver(SPRAY_SIGHT));
    haze.dust    = lifted * thick * extinctionOver(BLOWN_SIGHT);
    haze.indoors = now.fogIndoors;
    return haze;
}

} // namespace Vkm::Engine
