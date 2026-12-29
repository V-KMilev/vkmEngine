#include "frame/gl_screen_box.h"

#include <algorithm>
#include <limits>

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

namespace Vkm::Engine {

GLScreenBox GLScreenBox::of(const Math::AABB& box, const glm::mat4& view, const glm::mat4& viewProjection) {
    const float most = std::numeric_limits<float>::max();
    GLScreenBox seen{glm::vec2(most), glm::vec2(-most), most, -most};
    bool ahead = true;
    for (int corner = 0; corner < 8; ++corner) {
        const glm::vec4 at(
            (corner & 1) ? box.max.x : box.min.x,
            (corner & 2) ? box.max.y : box.min.y,
            (corner & 4) ? box.max.z : box.min.z,
            1.0f
        );
        const float     depth = -(view * at).z;
        const glm::vec4 clip  = viewProjection * at;
        seen.nearest  = std::min(seen.nearest, depth);
        seen.farthest = std::max(seen.farthest, depth);
        ahead = ahead && clip.w > glm::epsilon<float>();
        if (!ahead) continue;
        seen.low  = glm::min(seen.low, glm::vec2(clip) / clip.w);
        seen.high = glm::max(seen.high, glm::vec2(clip) / clip.w);
    }
    if (!ahead) {
        seen.low  = glm::vec2(-1.0f);
        seen.high = glm::vec2(1.0f);
    }
    return seen;
}

bool GLScreenBox::mayHide(const GLScreenBox& other) const {
    return nearest < other.farthest
        && glm::all(glm::lessThanEqual(low, other.high))
        && glm::all(glm::lessThanEqual(other.low, high));
}

} // namespace Vkm::Engine
