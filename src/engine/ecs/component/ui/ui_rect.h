#pragma once

#include <glm/glm.hpp>

namespace Vkm::Engine {

/// A rectangle on the screen, in pixels from the top left.
struct UIRect {
    glm::vec2 pos  = {0.0f, 0.0f};  ///< The top left corner.
    glm::vec2 size = {0.0f, 0.0f};

    glm::vec2 max() const { return pos + size; }

    bool contains(const glm::vec2& point) const {
        return point.x >= pos.x && point.x < pos.x + size.x
            && point.y >= pos.y && point.y < pos.y + size.y;
    }

    /**
     * @brief The part that this rectangle and another have in common.
     *
     * @param other The other rectangle.
     * @return The common part. Its size is never negative, and zero on some side when there is none.
     */
    UIRect intersected(const UIRect& other) const {
        const glm::vec2 lo = glm::max(pos, other.pos);
        const glm::vec2 hi = glm::min(max(), other.max());
        return UIRect{lo, glm::max(hi - lo, glm::vec2(0.0f))};
    }
};

} // namespace Vkm::Engine
