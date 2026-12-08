#include "offline/gl_shaded_region.h"

#include <glm/gtc/matrix_transform.hpp>

#include "base/math/axes.h"
#include "frame/light/gl_shadow_shape.h"

namespace Vkm::Engine {

Math::AABB captureRegion(const Math::AABB& box) {
    const glm::vec3 halves = box.halfExtent();
    const glm::vec3 grown(glm::max(halves.x, glm::max(halves.y, halves.z)));
    return {box.min - grown, box.max + grown};
}

ShadedRegion ShadedRegion::of(const Math::AABB& box, const glm::vec3& sun) {
    const glm::vec3 along = glm::normalize(sun);
    ShadedRegion shaded;
    shaded.toLight = glm::lookAt(glm::vec3(0.0f), along, Math::stableUp(along));

    const Math::AABB described = shaded.seen(box);
    const Math::AABB read      = shaded.seen(captureRegion(box));
    const glm::vec3 size       = described.max - described.min;
    shaded.margin        = glm::max(size.x, size.y) * SHADOW_RIM / (static_cast<float>(MAP_SIDE) - 2.0f * SHADOW_RIM);
    shaded.receivers.min = glm::vec3(glm::vec2(described.min), read.min.z) - shaded.margin;
    shaded.receivers.max = glm::vec3(glm::vec2(described.max), read.max.z) + shaded.margin;
    return shaded;
}

} // namespace Vkm::Engine
