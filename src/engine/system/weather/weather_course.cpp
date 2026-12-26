#include "system/weather/weather_course.h"

#include <algorithm>

namespace Vkm::Engine {

WeatherData WeatherCourse::at(double seconds) const {
    const double past  = std::max(seconds - start, 0.0);
    const double lasts = std::max(static_cast<double>(to.changeSeconds), 0.0);
    const double on    = past < lasts ? past / lasts : 1.0;
    const double share = on * on * (3.0 - 2.0 * on);

    // The integral of the share over the change, and then the whole of the new wind.
    const double eased  = lasts * on * on * on * (1.0 - 0.5 * on);
    const double during = std::min(past, lasts);
    const double under  = eased + past - during;
    const glm::dvec2 before(from.windVelocity());
    const glm::dvec2 after(to.windVelocity());

    WeatherData data;
    data.now           = on < 1.0 ? WeatherSettings::mix(from, to, static_cast<float>(share)) : to;
    data.wind.velocity = data.now.windVelocity();
    data.wind.gusts    = data.now.gusts;
    data.wind.travel   = travel + before * (during - eased) + after * under;
    data.rain.fall     = data.now.rain;
    data.rain.ground   = ground.after(to.rain, under);
    data.clouds.cover  = std::max(data.now.clouds, Rain::gathers(data.now.rain));
    data.clouds.travel = static_cast<double>(Clouds::ALOFT) * data.wind.travel + seconds * Clouds::ALWAYS;
    data.lightning     = Lightning::at(data.now.lightning, seconds);
    return data;
}

} // namespace Vkm::Engine
