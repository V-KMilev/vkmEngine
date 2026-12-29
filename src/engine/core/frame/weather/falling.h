#pragma once

#include <algorithm>

#include <glm/glm.hpp>

namespace Vkm::Engine {

/**
 * @brief How rain or snow falls: the wind drives half of it, and the other half sinks in the eddies among houses and trees, where the wind hardly carries it.
 *
 * The picture and a game that asks for the weather at a place (weatherAt) read the same numbers.
 */
struct Falling {
    static constexpr float MOST_SINK = 50.0f;  ///< How far something sinks on a meter of its way at the most, in meters: in still air there is no way.

    glm::vec4 speeds;      ///< Of its four sizes, small to large, in m/s.
    float     driven;      ///< The share of the wind that carries the third size, and so for the others that they all fall the same way.
    float     eddying;     ///< The same for what is in the eddies.
    float     lee;         ///< How far the shadow of a house sinks on a meter at the least, in meters: behind it the wind closes again.
    float     eddyingLee;  ///< The same for what is in the eddies.

    /// How far the driven stream (xy) and the other (zw) are carried while they sink a meter.
    glm::vec4 slants(const glm::vec2& wind) const { return glm::vec4(driven * wind, eddying * wind) / speeds.z; }

    /**
     * @brief How steep the shadow is that a roof or a wall throws in a stream.
     *
     * @param slant Of the stream, from slants().
     * @param least Its lee.
     * @return How far the shadow sinks on each meter that the wind goes, in meters.
     */
    static float sinks(const glm::vec2& slant, float least) {
        return std::clamp(1.0f / std::max(glm::length(slant), 1.0f / MOST_SINK), least, MOST_SINK);
    }
};

inline constexpr Falling FALLING_RAIN = {{4.0f, 6.0f, 7.8f, 9.0f}, 0.6f, 0.3f, 1.5f, 6.0f};  ///< Drops of 1 to 4 mm (Gunn and Kinzer 1949).
inline constexpr Falling FALLING_SNOW = {{1.0f, 1.1f, 1.2f, 1.4f}, 0.8f, 0.2f, 1.2f, 5.0f};

} // namespace Vkm::Engine
