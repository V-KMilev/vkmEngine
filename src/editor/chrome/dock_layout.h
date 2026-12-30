#pragma once

#include <optional>

#include "window_names.h"

namespace Vkm::Engine {

/**
 * @brief Whether the dockspace has a layout to restore.
 *
 * Call it before the dockspace is submitted in the frame.
 *
 * @param dockspace The dockspace's ImGui id.
 * @return True when ImGui has a node for it.
 */
bool hasLayout(unsigned int dockspace);

/**
 * @brief Throw the layout away and build the one that the first launch shows.
 *
 * Call it before the dockspace is submitted in the frame.
 *
 * @param dockspace The dockspace's ImGui id.
 * @param width     In screen pixels.
 * @param height    In screen pixels.
 */
void buildDefaultLayout(unsigned int dockspace, float width, float height);

/**
 * @brief Shrink the panels at the left and right of the view, but not below their smallest widths, until the view has its share of the dockspace.
 *
 * A side under its smallest width grows as far as that share allows.
 *
 * Call it before the dockspace is submitted, in a frame in which the width or the UI scale changed.
 *
 * @param dockspace The dockspace's ImGui id.
 * @param width     The dockspace's width this frame, in screen pixels.
 */
void fitSides(unsigned int dockspace, float width);

/**
 * @brief Whether a docked window has another one in front of it, whose tab is the chosen one.
 *
 * Call it after the dockspace is submitted in the frame.
 *
 * @param window The window's title.
 * @return False for a window that floats, and for one that has not been drawn yet.
 */
bool isBehind(const char* window);

/**
 * @brief Focus the view when it is drawn for the first time, and after it the window that was asked for.
 *
 * Without the view's turn, the focus would go to the window created last when one closes, and the Console's tab would come to the front.
 *
 * Call it once a frame, after the last window has ended.
 *
 * @param asked The window to bring to the front (showWindow), if any. It was drawn in this frame.
 */
void focusWindows(std::optional<EditorWindow> asked);

/**
 * @brief Give the next window the class of the viewport, whose dock node never has a tab bar.
 *
 * ImGui would mark a hidden tab bar with a triangle over the scene.
 */
void setViewportWindowClass();

} // namespace Vkm::Engine
