#include "system/weather/weather_sample.h"

#include "core/frame/weather/clouds.h"
#include "core/frame/weather/falling.h"
#include "core/frame/weather/weather_data.h"
#include "ecs/scene.h"

namespace Vkm::Engine {

namespace {

constexpr float OFF_GROUND = 0.1f;  // How far over a place the way down to it ends, in meters, for the ground it lies on not to count.

// How far what falls is blown while it sinks a meter, as the picture's map of what keeps it off has it.
glm::vec2 blownBy(const WeatherData& weather) {
    const Falling& falling = weather.now.rain > 0.0f ? FALLING_RAIN : FALLING_SNOW;
    const glm::vec2 slant(falling.slants(weather.wind.velocity));
    const float length = glm::length(slant);
    return length > 0.0f ? slant / (length * Falling::sinks(slant, falling.lee)) : slant;
}

// It looks down and not up, as a ray that begins in the ground would hit it at once.
bool isOpen(Scene& scene, const glm::vec3& point, const glm::vec2& blown, const QueryFilter& filter) {
    const glm::vec3 way = Clouds::FOOT * glm::vec3(blown.x, -1.0f, blown.y);
    const glm::vec3 end = point + glm::vec3(0.0f, OFF_GROUND, 0.0f);
    return !raycast(scene, end - way, way, glm::length(way), filter);
}

} // namespace

WeatherSample weatherAt(Scene& scene, const glm::vec3& point, const QueryFilter& filter) {
    WeatherSample here;
    const WeatherData* weather = scene.findState<WeatherData>();
    if (!weather) return here;
    here.wind = weather->wind.at({point.x, point.z});
    if (weather->falls() && isOpen(scene, point, blownBy(*weather), filter)) {
        here.rain = weather->now.rain;
        here.snow = weather->now.snow;
    }
    if (!weather->ground.isBare() && isOpen(scene, point, glm::vec2(0.0f), filter)) here.ground = weather->ground;
    return here;
}

} // namespace Vkm::Engine
