#pragma once

#include <cmath>
#include <limits>

#include <glm/glm.hpp>

namespace Vkm::Engine::Math {

/**
 * @brief An axis-aligned box.
 */
struct AABB {
    glm::vec3 min{0.0f};
    glm::vec3 max{0.0f};

    /**
     * @brief Whether the box has an extent, however small.
     *
     * @return True when every bound is finite, no max is below its min, and at least one axis has a length.
     */
    bool valid() const noexcept {
        bool numbers = true, ordered = true, extent = false;
        for (int axis = 0; axis < 3; ++axis) {
            numbers = numbers && std::isfinite(min[axis]) && std::isfinite(max[axis]);
            ordered = ordered && min[axis] <= max[axis];
            extent  = extent || min[axis] < max[axis];
        }
        return numbers && ordered && extent;
    }

    glm::vec3 center() const noexcept { return (min + max) * 0.5f; }

    glm::vec3 halfExtent() const noexcept { return (max - min) * 0.5f; }

    /// How far @p point is from the box, in the units of both; 0 inside.
    float distanceTo(const glm::vec3& point) const noexcept {
        return glm::distance(point, glm::clamp(point, min, max));
    }

    /// Whether the two boxes share a point, be it on a face of both.
    bool meets(const AABB& other) const noexcept {
        return glm::all(glm::lessThanEqual(min, other.max)) && glm::all(glm::lessThanEqual(other.min, max));
    }

    /**
     * @brief A box that holds nothing.
     *
     * The first expand() makes it exactly what it is expanded by.
     */
    static AABB empty() noexcept {
        const float most = std::numeric_limits<float>::max();
        return {glm::vec3(most), glm::vec3(-most)};
    }

    /// Grow the box so that it holds @p point.
    void expand(const glm::vec3& point) noexcept {
        min = glm::min(min, point);
        max = glm::max(max, point);
    }

    /// Grow the box so that it holds @p other.
    void expand(const AABB& other) noexcept {
        min = glm::min(min, other.min);
        max = glm::max(max, other.max);
    }
};

/**
 * @brief The axis-aligned box around @p local after a linear map and then an offset, by Arvo's method.
 *
 * @param linear The map.
 * @param offset Added after the map.
 * @param local  The box in its own space.
 * @return The box in the new space.
 */
inline AABB transform(const glm::mat3& linear, const glm::vec3& offset, const AABB& local) {
    AABB moved{offset, offset};
    for (int j = 0; j < 3; ++j) {
        const glm::vec3 a = linear[j] * local.min[j];
        const glm::vec3 b = linear[j] * local.max[j];
        moved.min += glm::min(a, b);
        moved.max += glm::max(a, b);
    }
    return moved;
}

/**
 * @brief The axis-aligned box in world space around a box in model space.
 *
 * @param matrix Model-to-world matrix.
 * @param local  Box in model space.
 * @return Box in world space.
 */
inline AABB transform(const glm::mat4& matrix, const AABB& local) {
    return transform(glm::mat3(matrix), glm::vec3(matrix[3]), local);
}

} // namespace Vkm::Engine::Math
