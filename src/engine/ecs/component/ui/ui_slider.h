#pragma once

#include <glm/common.hpp>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Lets the player set a value by dragging along a UIButton, which is the track.
 *
 * A change by the player queues a UIValueEvent, and one by the game does not.
 *
 * `fill` and `knob` need UIElement::blocksPointer off, or they take the press from the button.
 */
struct UISlider {
    float value    = 0.0f;
    float minValue = 0.0f;
    float maxValue = 1.0f;
    float step     = 0.0f;

    EntityId fill{};
    EntityId knob{};

    /**
     * @brief How far along the track the value is.
     *
     * @return 0 at minValue, 1 at maxValue, and 0 when the range is empty.
     */
    float fraction() const {
        const float range = maxValue - minValue;
        if (!(range > 0.0f)) return 0.0f;
        return glm::clamp((value - minValue) / range, 0.0f, 1.0f);
    }
};

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UISlider)
    VKM_F(value, "Set by a drag, within its range; write it to set the slider")
    VKM_F(minValue, "The value at the track's left end")
    VKM_F(maxValue, "The value at its right end")
    VKM_F(step, "What a drag snaps to, from Min Value; 0 is continuous")
    VKM_F(fill, "Grown to the value: best the track's child; none for no fill")
    VKM_F(knob, "Stood at the value: best the track's child; none for no knob")
VKM_REFLECT_END()
