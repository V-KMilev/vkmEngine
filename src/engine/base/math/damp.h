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

/// What is left of a gap that closes, and how fast it changes.
template<typename T>
struct Settling {
    T gap   = T(0.0f);
    T speed = T(0.0f);
};

/**
 * @brief A gap @p dt seconds on as a critically damped spring closes it, the same motion at every frame rate.
 *
 * It goes on at the speed that it has and comes to rest closed. One that starts at rest never swings past.
 *
 * @param from What is left of it now.
 * @param rate Per second. A gap at rest has a tenth left after TENTH_LEFT / rate seconds.
 * @param dt   The time on, in seconds.
 */
template<typename T>
Settling<T> settled(const Settling<T>& from, float rate, float dt) {
    const T carry     = (from.speed + from.gap * rate) * dt;
    const float decay = glm::exp(-rate * dt);
    return {(from.gap + carry) * decay, (from.speed - carry * rate) * decay};
}

constexpr float TENTH_LEFT = 3.89f;  ///< Where (1 + t) * exp(-t) is a tenth.

} // namespace Vkm::Engine::Math
