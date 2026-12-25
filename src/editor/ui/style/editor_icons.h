#pragma once

#include <imgui.h>

#include "editor_icon.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

/**
 * @brief Load the editor's icon font, Lucide, into the ImGui atlas, after the text font.
 *
 * @return Whether the font loaded. Without it, every icon is a plain square.
 */
bool loadEditorIconFont();

/**
 * @brief Draw an icon, centered on a point by the visible part of its glyph.
 *
 * @param dl   The draw list to add it to.
 * @param icon The icon to draw.
 * @param c    The center, in screen space.
 * @param r    Half the icon's size, in screen pixels.
 * @param col  The icon's color.
 */
void drawEditorIcon(ImDrawList* dl, EditorIcon icon, ImVec2 c, float r, ImU32 col);

/**
 * @brief Draw a square button with an icon.
 *
 * @param idStr   Unique in its id scope. It becomes "###<idStr>".
 * @param icon    The icon to draw.
 * @param tooltip Null for none. Shown also while the button is disabled.
 * @param size    The button's side, in screen pixels.
 * @param ink     The icon's color, or null for the text color. A pushed text color would also color the tooltip.
 * @return True on the frame the button is pressed.
 */
bool iconButton(
    const char* idStr,
    EditorIcon icon,
    const char* tooltip,
    float size,
    const ImVec4* ink = nullptr
);

/// The signs on play controls.
enum class Sign { Play, Pause, Step, Restart, Stop, Eject };

/**
 * @brief Draw a button as iconButton does, with a play control's @p sign.
 *
 * @param idStr   As in iconButton.
 * @param sign    What a press does.
 * @param tooltip Null for none.
 * @param size    The button's side, in screen pixels. The sign's own size does not depend on it.
 * @param ink     The sign's color, or null for the text color.
 * @return True on the frame the button is pressed.
 */
bool signButton(const char* idStr, Sign sign, const char* tooltip, float size, const ImVec4* ink = nullptr);

/**
 * @brief Draw a button as iconButton does, for something that is on or off.
 *
 * @param idStr   As in iconButton.
 * @param icon    The icon to draw.
 * @param on      Draws the icon in the accent color.
 * @param tooltip Null for none.
 * @param size    The button's side, in screen pixels.
 * @return True on the frame the button is pressed.
 */
bool iconToggle(const char* idStr, EditorIcon icon, bool on, const char* tooltip, float size);

/**
 * @brief Draw a button as iconButton does, for one of a few choices.
 *
 * @param idStr   As in iconButton.
 * @param icon    The icon to draw.
 * @param picked  Whether this button is the current choice.
 * @param tooltip Null for none.
 * @param size    The button's side, in screen pixels.
 * @return True on the frame the button is pressed.
 */
bool iconChoice(const char* idStr, EditorIcon icon, bool picked, const char* tooltip, float size);

} // namespace Vkm::Engine
