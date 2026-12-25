#pragma once

#include <algorithm>

#include <imgui.h>
#include <glm/glm.hpp>

#include "base/math/ray.h"

namespace Vkm::Engine {

/**
 * @brief The signed distance from a point in clip space to the near plane.
 *
 * The near plane is at z = -w. A test of w alone would let a point nearer than the plane through.
 *
 * @param clip The point in clip space.
 * @return Positive in front of the near plane, and negative behind it.
 */
inline float nearPlaneSide(const glm::vec4& clip) {
    return clip.z + clip.w;
}

/**
 * @brief The position on the screen of a world point in the viewport's rectangle.
 *
 * @param vp     The camera's view-projection matrix.
 * @param p      The point in the world.
 * @param vpMin  The viewport's top-left corner, in screen pixels.
 * @param vpSize The viewport's size, in screen pixels.
 * @param out    Takes the position, in screen pixels, unless this returns false.
 * @return False when the point is behind the near plane.
 */
inline bool projectToViewport(
    const glm::mat4& vp,
    const glm::vec3& p,
    ImVec2 vpMin,
    ImVec2 vpSize,
    ImVec2& out
) {
    const glm::vec4 clip = vp * glm::vec4(p, 1.0f);
    if (nearPlaneSide(clip) <= 0.0f) return false;
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out = ImVec2(vpMin.x + (ndc.x * 0.5f + 0.5f) * vpSize.x, vpMin.y + (0.5f - ndc.y * 0.5f) * vpSize.y);
    return true;
}

/**
 * @brief The ray in the world through a point on the screen.
 *
 * It is the inverse of projectToViewport().
 *
 * @param invView       The inverse of the camera's view matrix.
 * @param invProjection The inverse of the camera's projection matrix.
 * @param point         In screen pixels.
 * @param vpMin         The viewport's top-left corner, in screen pixels.
 * @param vpSize        The viewport's size, in screen pixels.
 * @return A ray from the near plane, with a unit direction.
 */
inline Math::Ray viewportRay(
    const glm::mat4& invView,
    const glm::mat4& invProjection,
    ImVec2 point,
    ImVec2 vpMin,
    ImVec2 vpSize
) {
    const glm::vec2 ndc(
        ((point.x - vpMin.x) / std::max(1.0f, vpSize.x)) * 2.0f - 1.0f,
        1.0f - ((point.y - vpMin.y) / std::max(1.0f, vpSize.y)) * 2.0f
    );
    return Math::rayThroughNdc(invView, invProjection, ndc);
}

} // namespace Vkm::Engine
