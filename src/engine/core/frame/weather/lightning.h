#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace Vkm::Engine {

/**
 * @brief The lightning over the scene at one moment.
 *
 * The strikes follow from the world's clock alone: time is cut into stretches, and a stretch's number says whether one strikes in it, when and where. So every computer with the same clock sees the same strike.
 */
struct Lightning {
    static constexpr double APART = 3.0;     ///< How long a stretch is, in seconds.
    static constexpr double LASTS = 0.8;     ///< The longest that a strike glows, in seconds.
    static constexpr double RESTS = 1.0;     ///< The least time between two strikes, in seconds. With at most three strokes in one, no second holds more than three flashes, which is what the eyes of all people bear (WCAG 2.3.1).
    static constexpr float  MOST  = 0.5f;    ///< The share of the stretches that have a strike in the heaviest storm.
    static constexpr double TILE  = 8000.0;  ///< The strikes' places repeat over the world after this, in meters along X and Z, so a storm stands over all of a large world.
    static constexpr float  SOUND = 343.0f;  ///< How fast the thunder travels, in m/s.

    /// One strike.
    struct Strike {
        int64_t    stretch = -1;               ///< Its stretch of time, which names it; -1 for no strike.
        double     start   = 0.0;              ///< On the world's clock, in seconds.
        glm::dvec2 place   = glm::dvec2(0.0);  ///< World X and Z, in the first tile.
        bool       falls   = false;            ///< Whether a bolt falls to the ground, or it flashes inside the clouds alone.

        /// The way from @p eye to the nearest place where it strikes: world X and Z, in meters.
        glm::vec2 from(const glm::dvec2& eye) const;
    };

    float  often = 0.0f;  ///< How often it strikes: 0 never, 1 as in the heaviest storm.
    float  glow  = 0.0f;  ///< How bright the strike is now: 1 as it begins, 0 between two.
    Strike strike;        ///< The one that glows now.

    /**
     * @brief The lightning at a moment.
     *
     * @param often   As the member.
     * @param seconds On the world's clock.
     */
    static Lightning at(float often, double seconds);
};

} // namespace Vkm::Engine
