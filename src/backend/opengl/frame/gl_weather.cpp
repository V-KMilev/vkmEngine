#include "frame/gl_weather.h"

#include <cmath>

#include <glm/gtc/constants.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/buffer/buffer.h"

#include "convention/gl_bindings.h"
#include "core/frame/weather/weather_data.h"

namespace Vkm::Engine {

namespace {

constexpr glm::dvec4 FLUTTERS_A_SECOND = {1.3, 1.7, 3.9, 5.1};  // Along X and Z in a light wind, then in the hardest. No two alike, so a leaf never swings along one line.
constexpr int64_t    SHAPES            = 4096;                  // How many strikes have a bolt and a glow of their own shape.
constexpr double     RING_CLOCK        = 1024.0;                // Where the clock of the rings on the puddles begins anew, in seconds: a whole number of their lives.
constexpr float      LIT_WITHIN        = 1500.0f;               // From this far, a strike lights the ground half as much as from overhead, in meters.
constexpr double     SMALL_CLOUDS      = 0.85;                  // How far the small clouds drift while the large ones drift 1.

glm::vec4 windOf(const Wind& wind) {
    const float speed = glm::length(wind.velocity);
    if (speed <= 0.0f) return glm::vec4(0.0f);
    return glm::vec4(wind.velocity / speed, speed, wind.gusts);
}

} // namespace

GLWeather::GLWeather() {
    m_still.send(WeatherUBO{});
}

GLWeather::~GLWeather() = default;

void GLWeather::update(const WeatherData& weather, const ShownClouds& clouds, const glm::vec3& eye, bool ground) {
    const WeatherData::Haze haze = weather.haze();
    WeatherUBO data;
    data.wind    = windOf(weather.wind);
    data.gusts   = weather.wind.gustWaves();
    data.flutter = glm::vec4(glm::fract(weather.seconds * FLUTTERS_A_SECOND) * glm::two_pi<double>());
    data.clouds  = cloudDrift(weather.clouds.travel, glm::dvec2(0.0));
    data.cover   = glm::vec4(clouds.newest.cover, clouds.newest.shade(), glm::vec2(glm::fract(weather.wind.travel / static_cast<double>(BLOWN_TILE))));
    data.before  = glm::vec4(clouds.last.cover, clouds.last.shade(), clouds.left, 0.0f);
    data.rain    = glm::vec4(weather.now.rain, weather.ground.wet, weather.ground.pools, std::fmod(weather.seconds, RING_CLOCK));
    data.snow    = glm::vec4(weather.ground.snow, ground ? 1.0f : 0.0f, 0.0f, 0.0f);
    data.air     = glm::vec4(haze.falling, haze.blown, weather.wind.strength(), haze.onlyOutdoors());
    data.fog     = glm::vec4(haze.fog, weather.now.fogHeight, 1.0f / weather.now.fogFalloff, haze.indoors);
    data.tint    = glm::vec4(weather.now.fogColor, haze.dust);
    if (weather.lightning.glow > 0.0f) {
        const Lightning::Strike& strike = weather.lightning.strike;
        const glm::vec2 away = strike.from({eye.x, eye.z});
        const float apart = glm::length(away) / LIT_WITHIN;
        const float shape = static_cast<float>(1 + strike.stretch % SHAPES);
        data.flash  = glm::vec4(glm::normalize(glm::vec3(away.x, Clouds::MIDDLE - eye.y, away.y)), weather.lightning.glow / (1.0f + apart * apart));
        data.strike = glm::vec4(away, weather.lightning.glow, strike.falls ? shape : -shape);
    }
    m_block.send(data);
    m_block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::WEATHER);
}

glm::vec4 GLWeather::cloudDrift(const glm::dvec2& travel, const glm::dvec2& eye) {
    const auto tiles = [](const glm::dvec2& meters) { return glm::fract(meters / static_cast<double>(CLOUD_TILE)); };
    return glm::vec4(tiles(travel - eye), tiles(SMALL_CLOUDS * travel - eye));
}

void GLWeather::bindStill() const {
    m_still.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::WEATHER);
}

} // namespace Vkm::Engine
