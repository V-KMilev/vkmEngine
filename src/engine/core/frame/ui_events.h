#pragma once

#include <string>

#include "ecs/entity.h"

namespace Vkm::Engine {

/**
 * @brief Fired when a UIButton is clicked: a press released over the same button.
 *
 * Delivered on the EventBus's next flush.
 */
struct UIClickEvent {
    EntityId entity;  ///< The button.
};

/**
 * @brief Fired when the pointer drags a UISlider, flips a UIToggle or steps a UIChoice; a value the game writes sends none.
 *
 * A toggle's or a choice's arrow's click fires a UIClickEvent as well.
 */
struct UIValueEvent {
    EntityId entity;  ///< The slider, toggle or choice.
    float    value;   ///< The slider's value; a toggle's 1 on, 0 off; a choice's index.
};

/// Fired when the player presses Enter in a UITextField that has the focus.
struct UISubmitEvent {
    EntityId    entity;  ///< The field.
    std::string text;    ///< What it holds, as its UIText shows it.
};

} // namespace Vkm::Engine
