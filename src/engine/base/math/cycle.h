#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine::Math {

/**
 * @brief How far into a cycle a clock is.
 *
 * @param seconds The time on the clock, in seconds.
 * @param period  In seconds. 0 always gives 0.
 * @return The share of the cycle that has passed, from 0 to 1.
 */
inline float cycle(double seconds, double period) {
    return period != 0.0 ? static_cast<float>(glm::fract(seconds / period)) : 0.0f;
}

} // namespace Vkm::Engine::Math
