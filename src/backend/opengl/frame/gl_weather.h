#pragma once

#include <array>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/block.h"

#include "core/frame/weather/clouds.h"
#include "core/frame/weather/wind.h"

namespace Vkm::Engine {

struct WeatherData;

/// The clouds that the sky shows (GLClouds): those of its newest dome, and those of the last one while it fades out.
struct ShownClouds {
    Clouds newest;
    Clouds last;
    float  left = 0.0f;  ///< How much of the last is still seen, 0 to 1. 0 too where the newest take as much of the sky.

    /// Whether any of the sunlight comes through them.
    bool letSunThrough() const { return newest.sunlight() > 0.0f || (left > 0.0f && last.sunlight() > 0.0f); }
};

/**
 * @brief The weather as the shaders read it.
 *
 * Matches WeatherBlock in shaders/opengl/include/wind.glsl, in std140.
 */
struct WeatherUBO {
    glm::vec4                               wind    = glm::vec4(0.0f);  ///< xy: the way the wind blows along X and Z, of length 1. z: its speed between the gusts, in m/s; 0 is still air. w: Wind::gusts.
    std::array<glm::vec4, Wind::GUST_WAVES> gusts{};                    ///< Wind::gustWaves().
    glm::vec4                               flutter = glm::vec4(0.0f);  ///< xyz: how far on the leaves' flutter is, in radians.
};

/**
 * @brief The WeatherBlock UBOs: the frame's weather, and still air for what is baked.
 *
 * A bake shares its programs with the frame, and must not keep a tree as a gust bent it.
 */
class GLWeather {
    public:
        GLWeather();
        ~GLWeather();

        GLWeather(const GLWeather& other) = delete;
        GLWeather& operator=(const GLWeather& other) = delete;

        GLWeather(GLWeather && other) = delete;
        GLWeather& operator=(GLWeather && other) = delete;

    public:
        /**
         * @brief Upload the weather and bind it, for the draws of a frame.
         *
         * @param weather The scene's, at the frame's moment.
         * @param seconds The world's clock.
         */
        void update(const WeatherData& weather, double seconds);

        /// Bind still air.
        void bindStill() const;

    private:
        Vkm::OpenGL::Block<WeatherUBO> m_block{"weather"};
        Vkm::OpenGL::Block<WeatherUBO> m_still{"weather_still"};
};

} // namespace Vkm::Engine
