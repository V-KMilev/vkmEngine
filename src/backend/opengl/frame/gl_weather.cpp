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
    data.flutter = glm::vec4(glm::fract(seconds * FLUTTERS_A_SECOND) * glm::two_pi<double>(), 0.0);
    m_block.send(data);
    m_block.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::WEATHER);
}

void GLWeather::bindStill() const {
    m_still.bind(GL_UNIFORM_BUFFER, GLBindings::UBOBindingPoints::WEATHER);
}

} // namespace Vkm::Engine
