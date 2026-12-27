#pragma once

#include <array>
#include <cstddef>

#include <glm/glm.hpp>

#include "base/math/aabb.h"

namespace Vkm::Engine {

/**
 * @brief The wind over the scene at one moment.
 *
 * Its gusts are a pattern that lies in the air and moves with it, so a gust rolls over a meadow. shaders/opengl/include/wind.glsl states the pattern and the sway again, term for term.
 */
struct Wind {
    static constexpr size_t GUST_WAVES = 4;

    static constexpr float STRONG  = 12.0f;  ///< A strong breeze, which moves large branches, in m/s. The wind pushes a plant by the square of its speed below it, and by the speed alone far above it, where the leaves lie along the air.
    static constexpr float HARDEST = 30.0f;  ///< The speed that drives rain and snow as hard as any, in m/s.
    static constexpr float MOST    = 5.0f;   ///< The hardest push on a plant: ten times that of a strong breeze.
    static constexpr float FLUTTER = 0.3f;   ///< The push that shakes a leaf which is as far from the stem as from the ground. One closer to the stem gets less.

    glm::vec2  velocity = glm::vec2(0.0f);   ///< Between the gusts: world X and Z, in m/s.
    float      gusts    = 0.0f;              ///< How much a gust adds and a lull takes, as a share of the speed.
    glm::dvec2 travel   = glm::dvec2(0.0);   ///< How far the air has moved since the scene began, in meters along X and Z. In double, so what drifts with it stays smooth for days.

    /**
     * @brief The waves whose sum is the pattern of the gusts, at this moment.
     *
     * @return For each wave, its wave vector along X and Z, its phase, and its height. The heights sum to 1.
     */
    std::array<glm::vec4, GUST_WAVES> gustWaves() const;

    /**
     * @brief The wind at a point, its gusts included.
     *
     * @param point World X and Z.
     * @return The velocity along X and Z, in m/s.
     */
    glm::vec2 at(const glm::vec2& point) const;

    /// How near the wind between the gusts is to HARDEST, by the square of its speed, as the push of the air grows: 0 in still air, 1 from there on.
    float strength() const;

    /// Whether the air moves at all.
    bool blows() const { return velocity != glm::vec2(0.0f); }

    /**
     * @brief The box a plant stays in however hard the wind blows.
     *
     * @param box   The plant's in still air.
     * @param model Places it. The plant's foot is the model's origin.
     * @param sway  MaterialAsset::sway.
     * @return @p box, wider by as far as its top can lean, and down to the foot, toward which a point sinks as it leans.
     */
    static Math::AABB roomToSway(const Math::AABB& box, const glm::mat4& model, float sway);
};

} // namespace Vkm::Engine
