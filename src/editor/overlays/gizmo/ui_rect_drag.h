#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <glm/glm.hpp>

#include "ecs/component/ui/ui_element.h"

namespace Vkm::Engine {

/// The part of a UI element's rectangle that a drag holds.
enum class RectHandle : uint8_t {
    None,
    Body,
    Left,
    Right,
    Top,
    Bottom,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
};

/**
 * @brief The element that a drag of @p handle by @p delta makes of @p start.
 *
 * An edge or a corner resizes it while the opposite side stays in place.
 *
 * The result is rounded to whole pixels. An axis whose length is only its size stays at least one pixel long.
 *
 * @param start  The element when the drag began.
 * @param handle The part that is held.
 * @param delta  How far the pointer has gone, in the canvas's reference pixels, with y down.
 * @return The element as the drag leaves it.
 */
inline UIElement dragRect(UIElement start, RectHandle handle, glm::vec2 delta) {
    if (handle == RectHandle::None) return start;
    if (handle == RectHandle::Body) {
        start.position = glm::round(start.position + delta);
        return start;
    }
    const bool left = handle == RectHandle::Left || handle == RectHandle::TopLeft
        || handle == RectHandle::BottomLeft;
    const bool right = handle == RectHandle::Right || handle == RectHandle::TopRight
        || handle == RectHandle::BottomRight;
    const bool top = handle == RectHandle::Top || handle == RectHandle::TopLeft
        || handle == RectHandle::TopRight;
    const bool bottom = handle == RectHandle::Bottom || handle == RectHandle::BottomLeft
        || handle == RectHandle::BottomRight;

    // A stretched axis (relativeSize) adds its size to a share of the parent's, so its size may be negative.
    const auto grow = [](float size, float by, bool stretched) {
        return std::round(stretched ? size + by : std::max(size + by, 1.0f)) - size;
    };
    const bool wide = start.relativeSize.x != 0.0f;
    const bool tall = start.relativeSize.y != 0.0f;
    const float dx  = right ? grow(start.size.x, delta.x, wide)
        : left ? -grow(start.size.x, -delta.x, wide) : 0.0f;
    const float dy = bottom ? grow(start.size.y, delta.y, tall)
        : top ? -grow(start.size.y, -delta.y, tall) : 0.0f;
    if (right)  start.position.x += dx * start.pivot.x;
    if (left)   start.position.x += dx * (1.0f - start.pivot.x);
    if (bottom) start.position.y += dy * start.pivot.y;
    if (top)    start.position.y += dy * (1.0f - start.pivot.y);
    start.size.x += right ? dx : -dx;
    start.size.y += bottom ? dy : -dy;
    return start;
}

} // namespace Vkm::Engine
