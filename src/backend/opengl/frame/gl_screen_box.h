#pragma once

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>

#include "base/math/aabb.h"

namespace Vkm::Engine {

/**
 * @brief What of the eye's view a world box can cover, and how far from the eye it lies.
 */
struct GLScreenBox {
    glm::vec2 low{-1.0f};       ///< Its lower-left corner in normalized device coordinates, -1 to 1 across the view.
    glm::vec2 high{1.0f};       ///< Its upper-right corner.
    float     nearest  = 0.0f;  ///< View depth of its nearest corner, in meters.
    float     farthest = 0.0f;  ///< View depth of its farthest corner.

    /**
     * @brief What an eye sees of @p box.
     *
     * @param box            A world box that holds something.
     * @param view           The eye's world to view.
     * @param viewProjection World to clip, as what the box bounds is drawn.
     * @return The whole view across for a box that reaches behind the eye.
     */
    static GLScreenBox of(const Math::AABB& box, const glm::mat4& view, const glm::mat4& viewProjection);

    /// Whether something in this box may stand before something in @p other, as the eye sees them.
    bool mayHide(const GLScreenBox& other) const;
};

} // namespace Vkm::Engine
