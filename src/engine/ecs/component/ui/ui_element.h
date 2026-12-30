#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "base/reflect/enum_names.h"
#include "ecs/component/ui/ui_rect.h"

namespace Vkm::Engine {

/**
 * @brief The rectangle of a part of the UI.
 *
 * Its `pivot` point is placed on its parent's `anchor` point, both from 0 to 1 from the top left.
 */
struct UIElement {
    /// The sides whose length comes from what is in the element: its words or its children.
    enum class Fit : uint8_t { None, Width, Height, Both, Count };

    glm::vec2 anchor   = {0.5f, 0.5f};
    glm::vec2 pivot    = {0.5f, 0.5f};
    glm::vec2 position = {0.0f, 0.0f};
    glm::vec2 size     = {100.0f, 100.0f};

    glm::vec2 relativeSize = {0.0f, 0.0f};

    float opacity = 1.0f;

    bool blocksPointer = true;

    bool clipChildren = false;

    Fit fit = Fit::None;

    UIRect screenRect = {};  ///< As laid out, in screen pixels. Empty for an element that was not laid out, such as a hidden one.

    /**
     * @brief Make an element with one point placed on the same point of its parent.
     *
     * @param anchorPivot The point, from 0 to 1 from the top left.
     * @param position    The offset from there, in reference pixels of the canvas.
     * @param size        In reference pixels of the canvas.
     * @return The element.
     */
    static UIElement at(const glm::vec2& anchorPivot, const glm::vec2& position, const glm::vec2& size) {
        UIElement element;
        element.anchor   = anchorPivot;
        element.pivot    = anchorPivot;
        element.position = position;
        element.size     = size;
        return element;
    }

    /// Whether the width (axis 0) or the height (axis 1) comes from what is in the element.
    bool fits(int axis) const { return fit == Fit::Both || fit == (axis == 0 ? Fit::Width : Fit::Height); }
};

} // namespace Vkm::Engine

VKM_ENUM_NAMES(::Vkm::Engine::UIElement::Fit, "None", "Width", "Height", "Both")

VKM_REFLECT_BEGIN(::Vkm::Engine::UIElement)
    VKM_F(anchor, 0.0f, 1.0f, "The parent's point it hangs from, 0 to 1 from the top left")
    VKM_F(pivot, 0.0f, 1.0f, "Its own point placed at the anchor")
    VKM_F(position, "Offset from the anchor, in reference pixels")
    VKM_F(size, -8192.0f, 8192.0f, "Reference pixels, added to Relative Size's share")
    VKM_F(relativeSize, 0.0f, 1.0f, "Its share of the parent's size, added to Size")
    VKM_F(fit, "Takes its size from its words or its children, and adds Size to it")
    VKM_F(opacity, 0.0f, 1.0f, "How opaque it and its subtree draw; at 0 it takes no clicks")
    VKM_F(blocksPointer, "Stops a click reaching what is behind it")
    VKM_F(clipChildren, "Bounds what is under it, drawn and clicked, to its rect")
VKM_REFLECT_END()
