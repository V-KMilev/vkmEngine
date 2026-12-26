#include "frame/gl_weather.h"

#include <cmath>

#include <glm/gtc/constants.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/buffer/buffer.h"

#include "convention/gl_bindings.h"
#include "core/frame/weather/weather_data.h"

namespace Vkm::Engine {

namespace {

constexpr glm::dvec3 FLUTTERS_A_SECOND = {1.3, 1.7, 1.1};  // Along X, Y and Z. No two alike, so a leaf never swings along one line.
constexpr double     RING_CLOCK        = 1024.0;           // Where the clock of the rings on the puddles begins anew, in seconds: a whole number of their lives.
constexpr double     SMALL_CLOUDS      = 0.85;             // How far the small clouds drift while the large ones drift 1.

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

void GLWeather::update(const WeatherData& weather, double seconds) {
    WeatherUBO data;
    data.wind    = windOf(weather.wind);
    data.gusts   = weather.wind.gustWaves();
    data.flutter = glm::vec4(glm::fract(weather.seconds * FLUTTERS_A_SECOND) * glm::two_pi<double>());
    data.clouds  = cloudDrift(weather.clouds.travel, glm::dvec2(0.0));
    data.cover   = glm::vec4(weather.clouds.cover, weather.clouds.shade(), 0.0f, 0.0f);
    data.rain    = glm::vec4(weather.rain.fall, weather.rain.ground.wet, weather.rain.ground.pools, std::fmod(seconds, RING_CLOCK));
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
