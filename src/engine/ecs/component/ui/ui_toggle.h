#pragma once

#include <glm/glm.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Makes a UIButton a switch, which a click turns on or off.
 *
 * A click queues a UIValueEvent with 1 for on and 0 for off, and a change by the game does not.
 *
 * `knob` needs UIElement::blocksPointer off, or it takes the press from the button.
 */
struct UIToggle {
    bool      on      = false;
    glm::vec4 onColor = {0.0f, 0.0f, 0.0f, 0.0f};

    EntityId knob{};
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UIToggle)
    VKM_F(on, "Set by a click; write it to set the toggle")
    VKM_F(onColor, "The button at rest while on; clear keeps Normal Color")
    VKM_F(knob, "At its parent's left end when off, the right when on: best the button's child; none for no knob")
VKM_REFLECT_END()
