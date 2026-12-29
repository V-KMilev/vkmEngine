#pragma once

#include "ecs/entity.h"

namespace Vkm::Engine {

class Scene;
struct FrameContext;
struct UIPlace;

/**
 * @brief The UISystem's part for the UITextFields: what the keys type into the one that has the focus (TextFocus), and where its line and its caret stand.
 *
 * See docs/ui/using.md, "Text fields".
 */
namespace TextFields {

inline constexpr float CARET_BLINK = 0.5f;  ///< Seconds the caret shows, then hides, while nothing is typed.

/**
 * @brief Give @p field the focus, with its caret at the character boundary nearest the pointer.
 *
 * @param ctx      Gives the scene and the font.
 * @param field    Has a UITextField.
 * @param pointerX In reference pixels from the field's left (UIButton::pointer).
 * @param width    The field's, in reference pixels (UIButton::resolvedSize).
 */
void click(FrameContext& ctx, EntityId field, float pointerX, float width);

/// Type this frame's text and editing keys into the field that has the focus: Enter submits it, and Escape takes the focus away.
void type(FrameContext& ctx);

/// Show the caret of @p field, blinking, while the field has the focus, and clear it otherwise.
void showCaret(Scene& scene, EntityId field);

/**
 * @brief Where the line of @p field is drawn, and stand its caret in it while the field has the focus.
 *
 * @param ctx   Gives the scene and the font.
 * @param field One without a UITextField changes nothing.
 * @param place Where the field is laid out.
 * @return @p place while the line fits in it. A wider line is cut at the field's sides, and shows its start, or the caret while the field has the focus.
 */
UIPlace placeLine(FrameContext& ctx, EntityId field, const UIPlace& place);

/// Take the focus from a field that is hidden or gone, and tell InputMap whether one has the keys.
void settle(FrameContext& ctx);

} // namespace TextFields

} // namespace Vkm::Engine
