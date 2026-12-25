#pragma once

#include <cstddef>
#include <cstdint>

#include "base/reflect/reflect.h"
#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;

/**
 * @brief Makes a UIButton with a UIText a field that the player types into.
 *
 * A click gives it the focus, Enter queues a UISubmitEvent, and Escape, a click elsewhere or hiding the field takes the focus away.
 *
 * While it has the focus, the keys reach no action. Its text is the UIText's, on one line, which a field too narrow for it cuts at its sides and scrolls to keep the caret in sight.
 */
struct UITextField {
    EntityId caret{};
    uint32_t maxLength = 0;
};

/**
 * @brief The text field that the player types into: a scene has one at the most, in its Scene::state.
 *
 * focusField() gives it.
 */
struct TextFocus {
    EntityId    field{};           ///< Null while none has the focus.
    std::size_t caretAt   = 0;     ///< Where the caret stands, in bytes of the text.
    float       caretTime = 0.0f;  ///< Seconds since the field got the focus or was typed into, for the blink.
    float       lineStart = 0.0f;  ///< Where a line wider than the field starts, in reference pixels from the field's left: 0 or less.
};

/**
 * @brief Give @p field the focus, its caret after its text, and take it from the field that had it.
 *
 * The field that has it already changes nothing.
 *
 * The keys type into it from the next frame, so the key that opened a chat line is not in it.
 *
 * @param scene The world @p field is in.
 * @param field Its UITextField's entity. One with none, or a null one, only takes the focus away.
 */
void focusField(Scene& scene, EntityId field);

} // namespace Vkm::Engine

VKM_REFLECT_BEGIN(::Vkm::Engine::UITextField)
    VKM_F(caret, "A thin UI Image at the caret, blinking while it has the focus and clear otherwise: best its child; none for no caret")
    VKM_F(maxLength, "The most characters the player can type into it; 0 for any number")
VKM_REFLECT_END()
