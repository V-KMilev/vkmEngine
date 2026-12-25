#pragma once

#include <imgui.h>

namespace Vkm::Engine {

/**
 * @brief Submit the workspace's dockspace, and draw each panel docked in it as a rounded surface on the window's background.
 *
 * @param dockspace The dockspace's ImGui id.
 * @param size      In screen pixels.
 */
void islandDockSpace(ImGuiID dockspace, ImVec2 size);

/**
 * @brief Draw the border and the shadow of every window that floats this frame, menus and tooltips too.
 *
 * Call once a frame, after the last window has ended.
 */
void drawFloatingEdges();

/**
 * @brief Draw the shadow around a floating rectangle.
 *
 * It reaches further below than above.
 *
 * @param dl       The draw list. Draw the rectangle itself after this.
 * @param min      The rectangle's top left corner, in screen pixels.
 * @param max      Its bottom right corner.
 * @param rounding The radius of its corners.
 * @param opacity  0 to 1. Pass the rectangle's own opacity while it fades out.
 */
void floatShadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float opacity);

} // namespace Vkm::Engine
