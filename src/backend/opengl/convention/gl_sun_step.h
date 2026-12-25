#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine {

/// Steps a component of a sun's or moon's direction is told apart in: about half a degree.
inline constexpr float SUN_STEPS = 128.0f;

/**
 * @brief The one rule for whether the sun or the moon moved, for everything baked under it: the sky's light (SkyParams), the captures' sun map (GLCaptureShadow) and what lit a capture (lightingDigest).
 *
 * Every bake moves on at the same step, not every frame the sun moves.
 *
 * @param direction A direction, of any length; none for a zero one.
 * @return It, unit length, in steps of 1/SUN_STEPS a component.
 */
inline glm::vec3 sunStep(const glm::vec3& direction) {
    const float length = glm::length(direction);
    if (length <= 0.0f) return glm::vec3(0.0f);
    return glm::round(direction / length * SUN_STEPS) / SUN_STEPS;
}

} // namespace Vkm::Engine
