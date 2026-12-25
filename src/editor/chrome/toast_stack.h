#pragma once

#include <optional>

#include <imgui.h>

#include "console_view.h"

namespace Vkm::Engine {

class Toasts;

/**
 * @brief Draws the toasts in a centered stack, the oldest at the top.
 *
 * It keeps no state of its own.
 */
namespace ToastStack {

/**
 * @brief Count @p toasts down by @p deltaTime and draw them.
 *
 * A click on a toast removes it, and time stops for them while the pointer is over them.
 *
 * @param toasts    The toasts to show.
 * @param deltaTime Seconds of real time since the last draw.
 * @param head      The middle of the stack's top edge, in screen pixels.
 * @return The Console view that a clicked toast opens, if it has one.
 */
std::optional<ConsoleView> draw(Toasts& toasts, float deltaTime, ImVec2 head);

} // namespace ToastStack

} // namespace Vkm::Engine
