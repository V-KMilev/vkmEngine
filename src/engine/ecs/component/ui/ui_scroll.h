#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"

namespace Vkm::Engine {

/**
 * @brief Lets the content of an element scroll inside it, and cuts off what lies outside.
 *
 * docs/ui/using.md, "Clipping and scrolling", says what the wheel scrolls.
 */
struct UIScroll {
    glm::vec2 offset = {0.0f, 0.0f};

    float wheelStep = 60.0f;

    glm::vec2 contentSize = {0.0f, 0.0f};  ///< What the entities below really draw, in reference pixels. Not saved.

    glm::vec2 viewSize = {0.0f, 0.0f};  ///< This element as laid out, in reference pixels. Not saved.

    /**
     * @brief How far the content can scroll on each axis.
     *
     * @return In reference pixels, never negative.
     */
    glm::vec2 range() const { return glm::max(contentSize - viewSize, glm::vec2(0.0f)); }
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIScroll)
    VKM_F(offset, "How far the content has scrolled, in reference pixels")
    VKM_F(wheelStep, 1.0f, 500.0f, "Reference pixels a wheel notch moves it")
VKM_REFLECT_END()
