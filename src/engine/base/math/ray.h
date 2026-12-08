#pragma once

#include <optional>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include "base/math/aabb.h"

namespace Vkm::Engine::Math {

/**
 * @brief A line that starts at a point in world space and goes on in one direction.
 */
struct Ray {
    glm::vec3 origin{0.0f};
    glm::vec3 direction{0.0f, 0.0f, -1.0f};  ///< Unit length.
};

/**
 * @brief The ray in world space that is seen at a point of the image.
 *
 * It starts on the near plane, as an orthographic camera has no eye point.
 *
 * The ray is worked out in view space, so its error does not grow with the eye's distance from the world's origin.
 *
 * @param invView       The inverse of the view matrix.
 * @param invProjection The inverse of the projection matrix.
 * @param ndc           From -1 to 1 on both axes, with +y up.
 * @return The ray from the near plane toward the far one.
 */
inline Ray rayThroughNdc(const glm::mat4& invView, const glm::mat4& invProjection, const glm::vec2& ndc) {
    const glm::vec4 nearPoint = invProjection * glm::vec4(ndc, -1.0f, 1.0f);
    const glm::vec4 farPoint  = invProjection * glm::vec4(ndc,  1.0f, 1.0f);
    // From the near point to the far one, neither divided by its w: both w are positive.
    const glm::vec3 along  = glm::vec3(farPoint) * nearPoint.w - glm::vec3(nearPoint) * farPoint.w;
    const glm::vec3 origin = glm::vec3(nearPoint) / nearPoint.w;
    return Ray{glm::vec3(invView * glm::vec4(origin, 1.0f)), glm::normalize(glm::mat3(invView) * along)};
}

/**
 * @brief Whether a ray hits a box, by the slab method.
 *
 * @param origin    In world space.
 * @param invDir    1 / direction, for each component.
 * @param box       In world space.
 * @param[out] tHit The distance to where the ray enters the box, or leaves it when the origin is inside.
 * @return True when the ray hits the box ahead of its origin.
 */
inline bool rayIntersectsAABB(
    const glm::vec3& origin,
    const glm::vec3& invDir,
    const AABB& box,
    float& tHit
) noexcept {
    const glm::vec3 t0 = (box.min - origin) * invDir;
    const glm::vec3 t1 = (box.max - origin) * invDir;

    const glm::vec3 tMinV = glm::min(t0, t1);
    const glm::vec3 tMaxV = glm::max(t0, t1);

    float tMin = glm::max(glm::max(tMinV.x, tMinV.y), tMinV.z);
    float tMax = glm::min(glm::min(tMaxV.x, tMaxV.y), tMaxV.z);

    // From inside the box, tMin is negative and would win against everything really hit.
    tHit = tMin > 0.0f ? tMin : tMax;
    return tMax >= tMin && tMax >= 0.0f;
}

/**
 * @brief Where a ray meets the level plane at a height.
 *
 * @param ray In world space.
 * @param y   The plane's height.
 * @return The point, or none when the ray is level or points away from the plane.
 */
inline std::optional<glm::vec3> rayHitsLevel(const Ray& ray, float y) noexcept {
    if (glm::abs(ray.direction.y) < glm::epsilon<float>()) return std::nullopt;
    const float t = (y - ray.origin.y) / ray.direction.y;
    if (t <= 0.0f) return std::nullopt;
    return ray.origin + ray.direction * t;
}

} // namespace Vkm::Engine::Math
