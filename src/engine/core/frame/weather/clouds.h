#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine {

/**
 * @brief The clouds over the scene at one moment: one layer of them, which lies in the air and drifts with it.
 *
 * The heights are over the scene's zero, in meters.
 */
struct Clouds {
    static constexpr float FOOT    = 1400.0f;   ///< Where the clouds begin.
    static constexpr float MIDDLE  = 2100.0f;   ///< Where most of what the eye sees of them is.
    static constexpr float TOP     = 3400.0f;   ///< What the highest of them reach.
    static constexpr float AIR     = 26000.0f;  ///< How far off the air takes all but a third of a cloud away.
    static constexpr float GLOW    = 0.14f;     ///< How bright a closed cover is from below, per unit of the sunlight that falls on it.
    static constexpr float THROUGH = 0.22f;     ///< The share of the sunlight that comes through the thickest heap of them.

    static constexpr float      ALOFT = 1.5f;      ///< How fast the air up there moves, as a share of the wind on the ground.
    static constexpr glm::dvec2 ALWAYS{5.0, 2.0};  ///< The drift of the clouds on a still day, in m/s along X and Z.

    float      dark   = 0.0f;             ///< The share of the light on them that the rain in them keeps, 0 to 1.
    float      cover  = 0.0f;             ///< How much of the sky they take: 0 for none, 1 for a closed cover.
    glm::dvec2 travel = glm::dvec2(0.0);  ///< How far they have drifted since the scene began, in meters along X and Z.

    /// How far the heaps of cloud have grown into one closed layer, 0 to 1.
    float closed() const;

    /// The share of the sunlight that comes through the thickest of them: none through a closed cover, which glows instead.
    float shade() const;

    /// The share of the sunlight that reaches the ground, as a mean over the gaps and the shadows.
    float sunlight() const;
};

} // namespace Vkm::Engine
