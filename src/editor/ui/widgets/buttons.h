#pragma once

#include <imgui.h>

namespace Vkm::Engine {

/**
 * @brief Confirm is the one main action of a dialog, a settings window or a screen.
 *
 * Destroy cannot be undone.
 */
enum class ButtonRole { Plain, Confirm, Destroy };

/**
 * @brief The width of a button with the text @p label, or a fixed minimum.
 *
 * @param label The button's text.
 * @return The width in screen pixels.
 */
float buttonWidth(const char* label);

/**
 * @brief Draw a button in the color of its @p role.
 *
 * @param label The button's text, which is also its id.
 * @param role  What the button does.
 * @param width In screen pixels, usually buttonWidth's.
 * @return Whether it was pressed.
 */
bool actionButton(const char* label, ButtonRole role, float width);

/// The size of a pillButton with the text @p label, in screen pixels.
ImVec2 pillSize(const char* label);

/**
 * @brief Draw a button with round ends that lies over the thing it acts on.
 *
 * @param label The button's text, which is also its id.
 * @return Whether it was pressed.
 */
bool pillButton(const char* label);

/**
 * @brief Draw the button of an empty panel, centered under its heading.
 *
 * @param label The button's text.
 * @return Whether it was pressed.
 */
bool emptyStateAction(const char* label);

/**
 * @brief Move the cursor so that the next item is centered in the rest of the row.
 *
 * @param width The next item's width, in screen pixels.
 */
void centerNextItem(float width);

/**
 * @brief Go on along the line when the next item fits in what is left of it, and on the next line when it does not.
 *
 * @param width The next item's width, in screen pixels.
 */
void flowTo(float width);

/// One choice of a segmented control.
struct Segment {
    const char*   label   = "";       ///< Does not need to be unique.
    const ImVec4* tint    = nullptr;  ///< The text's color, or null for the normal one.
    const char*   tooltip = nullptr;  ///< Null for none.
};

/**
 * @brief Draw a row of choices as one joined control, with the chosen one filled.
 *
 * @param id       The control's ImGui id.
 * @param segments The choices, left to right.
 * @param count    The number of choices.
 * @param chosen   An index, changed when another choice is clicked.
 * @return Whether the choice changed.
 */
bool segmentedControl(const char* id, const Segment* segments, int count, int* chosen);

/**
 * @brief Draw a small round button that turns a filter on and off.
 *
 * @param label The text. What follows "###" is the id alone, for a text that changes.
 * @param on    Changed by a click.
 * @param color Its color while on.
 * @return Whether it was clicked.
 */
bool toggleChip(const char* label, bool* on, const ImVec4& color);

} // namespace Vkm::Engine
