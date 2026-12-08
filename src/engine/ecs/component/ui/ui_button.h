#pragma once

#include <cstdint>

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/component/ui/ui_shape.h"

namespace Vkm::Engine {

/**
 * @brief A button, drawn over the rectangle of its element.
 *
 * A press that began on it and is released over it queues a UIClickEvent.
 */
struct UIButton {
    enum class State : uint8_t { Normal, Hover, Pressed, Disabled };

    glm::vec4 normalColor   = {0.18f, 0.20f, 0.26f, 0.95f};
    glm::vec4 hoverColor    = {0.26f, 0.30f, 0.40f, 0.95f};
    glm::vec4 pressedColor  = {0.12f, 0.14f, 0.18f, 0.95f};
    glm::vec4 disabledColor = {0.15f, 0.15f, 0.17f, 0.60f};

    UIShape shape;
    bool    interactable = true;

    // Not saved. The UISystem writes these each frame, from where the button was last drawn.
    State     state        = State::Normal;
    bool      held         = false;            ///< Whether a press that began on the button is still down, wherever the pointer is.
    glm::vec2 pointer      = glm::vec2(0.0f);  ///< In reference pixels from the element's top left corner.
    glm::vec2 resolvedSize = glm::vec2(0.0f);  ///< The size as laid out, in reference pixels.

    /**
     * @brief The background color for the current state.
     *
     * @return The color for `state`.
     */
    const glm::vec4& colorForState() const {
        // No default case, so the compiler warns about a missing state.
        switch (state) {
            case State::Normal:   return normalColor;
            case State::Hover:    return hoverColor;
            case State::Pressed:  return pressedColor;
            case State::Disabled: return disabledColor;
        }
        return normalColor;
    }
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIButton)
    VKM_F(normalColor)
    VKM_F(hoverColor)
    VKM_F(pressedColor)
    VKM_F(disabledColor)
    VKM_F(shape, "Corners, edge and fade, whatever state colors it")
    VKM_F(interactable, "Off it takes no clicks and draws in Disabled Color")
VKM_REFLECT_END()
