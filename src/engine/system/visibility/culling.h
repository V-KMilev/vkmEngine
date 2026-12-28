#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "base/math/aabb.h"
#include "base/math/frustum.h"

namespace Vkm::Engine {

/// Per-frame data the culls read.
struct VisibilityContext {
    Math::Frustum frustum;
    glm::vec3     cameraPosition{0.0f};  ///< World space.
    glm::mat4     view{1.0f};

    float screenSizeThresholdSq = 0.0f;  ///< (MIN_PIXELS / (projScaleY * viewportHeight))^2.
    float lodDistanceScale      = 1.0f;  ///< MeshAsset::REFERENCE_P11 over the view's projection[1][1]. Scales a distance that picks a level of detail.

    bool perspective = true;  ///< False turns screen-size culling off, as orthographic size does not fall with distance.
};

/// The screen-size cull, after the frustum test (Math::frustumIntersectsAABB).
namespace Culling {

constexpr float MIN_PIXELS = 3.0f;  ///< In screen pixels: smaller objects are culled, and fade out above it (FADE_BAND).

constexpr float FADE_BAND = 0.075f;  ///< A fade's width, as a share of where it starts: the next level of detail past a level's range, an object near MIN_PIXELS, and a plant near its layer's reach (RenderObjects::fades).

constexpr float WHOLE = 1.0f + FADE_BAND;  ///< An object this many times over its limit is drawn whole: its size over MIN_PIXELS, or a plant's reach over its distance. Under this it fades, and under 1 the eye does not see it.

/**
 * @brief The size the AABB's bounding sphere projects to, over MIN_PIXELS.
 *
 * @param bounds  World-space AABB.
 * @param context Supplies the view and screenSizeThresholdSq.
 * @return How many times MIN_PIXELS the box spans. Infinite behind the camera, under an orthographic view or with a zero viewport.
 */
inline float sizeOverCull(const Math::AABB& bounds, const VisibilityContext& context) {
    constexpr float UNCULLED = std::numeric_limits<float>::infinity();
    if (!context.perspective) return UNCULLED;

    const glm::vec3 worldHalfExtent = bounds.halfExtent();
    const float worldRadiusSq = glm::dot(worldHalfExtent, worldHalfExtent);

    const glm::vec3 viewCenter = glm::vec3(context.view * glm::vec4(bounds.center(), 1.0f));
    const float depth   = -viewCenter.z;
    const float limitSq = context.screenSizeThresholdSq * (depth * depth);
    if (depth <= glm::epsilon<float>() || limitSq <= 0.0f) return UNCULLED;

    return std::sqrt(worldRadiusSq / limitSq);
}

/**
 * @brief How many times its own size an object is drawn, on the axis that is scaled most.
 *
 * Its levels of detail start that many times as far away (MeshAsset::drawnFrom).
 *
 * @param model The object's world matrix.
 * @return The length of the longest axis.
 */
inline float largestScale(const glm::mat4& model) {
    const auto lengthSq = [&](int axis) { return glm::dot(glm::vec3(model[axis]), glm::vec3(model[axis])); };
    return std::sqrt(std::max({lengthSq(0), lengthSq(1), lengthSq(2)}));
}

} // namespace Culling

} // namespace Vkm::Engine
