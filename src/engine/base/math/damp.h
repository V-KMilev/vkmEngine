#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine::Math {

/**
 * @brief The share of the way to a target to move this frame, the same motion at every frame rate: `value = mix(value, target, damp(rate, dt))`.
 *
 * @param rate Per second. After ln(10) / rate seconds, a tenth of the way is left.
 * @param dt   The length of the frame in seconds.
 * @return The share, from 0 to 1.
 */
inline float damp(float rate, float dt) { return 1.0f - glm::exp(-rate * dt); }

} // namespace Vkm::Engine::Math
