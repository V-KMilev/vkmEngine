#pragma once

#include <cmath>
#include <limits>

#include <glm/glm.hpp>

namespace Vkm::Engine::Math {

// Right-handed, as in glm (docs/core/architecture.md, "Conventions").
inline const glm::vec3 WORLD_UP      = {0.0f, 1.0f,  0.0f};
inline const glm::vec3 WORLD_FORWARD = {0.0f, 0.0f, -1.0f};
inline const glm::vec3 WORLD_RIGHT   = {1.0f, 0.0f,  0.0f};

inline constexpr float LEVEL_SINE_SQ = 1e-6f;  ///< A unit vector whose level part has a squared length below this points straight up or down.

/**
 * @brief Whether a vector has a direction that dividing by its length gives.
 *
 * @param v Any vector.
 * @return False for zero, and for one so short that its squared length is no normal float.
 */
inline bool hasDirection(const glm::vec3& v) { return glm::dot(v, v) >= std::numeric_limits<float>::min(); }

/**
 * @brief The direction along the ground that a direction points in.
 *
 * @param direction A unit vector.
 * @return A level unit vector, or zero when @p direction points straight up or down (LEVEL_SINE_SQ).
 */
inline glm::vec3 leveled(const glm::vec3& direction) {
    const glm::vec3 flat = direction - WORLD_UP * glm::dot(direction, WORLD_UP);
    const float sq = glm::dot(flat, flat);
    return sq > LEVEL_SINE_SQ ? flat / std::sqrt(sq) : glm::vec3(0.0f);
}

/**
 * @brief An up axis that is never parallel to @p dir, for a lookAt matrix or a basis around @p dir.
 *
 * @param dir A unit vector.
 * @return World +Y, or +Z when @p dir is nearly vertical.
 */
inline glm::vec3 stableUp(const glm::vec3& dir) {
    return std::abs(dir.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
}

} // namespace Vkm::Engine::Math
