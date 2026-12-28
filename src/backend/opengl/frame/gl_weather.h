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
 * Matches WeatherBlock in shaders/opengl/include/weather.glsl, in std140.
 */
struct WeatherUBO {
    glm::vec4                               wind    = glm::vec4(0.0f);  ///< xy: the way the wind blows along X and Z, of length 1. z: its speed between the gusts, in m/s; 0 is still air. w: Wind::gusts.
    std::array<glm::vec4, Wind::GUST_WAVES> gusts{};                    ///< Wind::gustWaves().
    glm::vec4                               flutter = glm::vec4(0.0f);  ///< How far on the leaves' flutter is, in radians: along X and Z in a light wind, then in the hardest.
    glm::vec4                               clouds  = glm::vec4(0.0f);  ///< cloudDrift(), over the scene's zero.
    glm::vec4                               cover   = glm::vec4(0.0f);  ///< x: Clouds::cover of ShownClouds::newest. y: its Clouds::shade(). zw: how far the air has moved along X and Z, in tiles of BLOWN_TILE.
    glm::vec4                               before  = glm::vec4(0.0f);  ///< xy: the same of ShownClouds::last. z: ShownClouds::left. w: unused.
    glm::vec4                               rain    = glm::vec4(0.0f);  ///< x: how hard it rains. y: WeatherGround::wet. z: WeatherGround::pools. w: the clock of the rings on the puddles, in seconds.
    glm::vec4                               snow    = glm::vec4(0.0f);  ///< x: WeatherGround::snow. y: 1 where GLSnow::knowsGround(). zw: unused.
    glm::vec4                               air     = glm::vec4(0.0f);  ///< x: Haze::falling. y: Haze::blown. z: Wind::strength(). w: Haze::onlyOutdoors().
    glm::vec4                               fog     = glm::vec4(0.0f);  ///< x: Haze::fog. y: WeatherSettings::fogHeight. z: 1 over WeatherSettings::fogFalloff. w: Haze::indoors.
    glm::vec4                               tint    = glm::vec4(0.0f);  ///< rgb: WeatherSettings::fogColor. w: Haze::dust.
    glm::vec4                               flash   = glm::vec4(0.0f);  ///< xyz: toward the strike in the clouds, of length 1. w: how brightly it lights the eye's place; 0 for no flash.
    glm::vec4                               strike  = glm::vec4(0.0f);  ///< xy: the way to it along X and Z, in meters. z: how bright it is itself. w: a number of its own, above 0 for one that falls to the ground and below 0 for one that stays in the clouds.
};

/**
 * @brief The WeatherBlock UBOs: the frame's weather, and still air for what is baked.
 *
 * A bake shares its programs with the frame, and must not keep a tree as a gust bent it.
 */
class GLWeather {
    public:
        static constexpr float CLOUD_TILE = 84000.0f;  ///< What the pattern of where clouds stand repeats after, in meters: whole tiles of their body (GLClouds::BODY_TILE), which its map holds too.
        static constexpr float BLOWN_TILE = 256.0f;    ///< And the pattern of what the wind tears off the ground.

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
         * @param clouds  Those that the sky shows of it, whose shade lies on the ground.
         * @param eye     Where it is seen from.
         * @param ground  GLSnow::knowsGround().
         */
        void update(const WeatherData& weather, const ShownClouds& clouds, const glm::vec3& eye, bool ground);

        /// Bind still air.
        void bindStill() const;

        /**
         * @brief How far the two halves of the pattern of where clouds stand have drifted, for cloudOver() in shaders/opengl/include/clouds.glsl.
         *
         * @param travel How far they have been carried (Clouds::travel), in meters along X and Z.
         * @param eye    From where the pattern is counted. The small clouds drift slower than the large ones, over an eye that both have in common.
         * @return In tiles of the pattern: the large clouds' xy, the small ones' zw.
         */
        static glm::vec4 cloudDrift(const glm::dvec2& travel, const glm::dvec2& eye);

    private:
        Vkm::OpenGL::Block<WeatherUBO> m_block{"weather"};
        Vkm::OpenGL::Block<WeatherUBO> m_still{"weather_still"};
};

} // namespace Vkm::Engine
