#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <imgui.h>

#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

/// The parts of a line that fit a width: the bytes [0, head) and [tail, size).
struct MiddleCut {
    size_t head      = 0;
    size_t tail      = 0;
    float  headWidth = 0.0f;   ///< The width of [0, head), in pixels.
    bool   cut       = false;  ///< False when the line fits whole.
};

/**
 * @brief Find where to cut @p text in its middle, between whole characters, so that it fits @p maxWidth in the current font.
 */
MiddleCut middleCut(std::string_view text, float maxWidth);

/**
 * @brief Draw @p text at @p at, cut in its middle when it is wider than @p maxWidth.
 *
 * @return Whether the text was cut.
 */
bool drawElided(ImDrawList* dl, const ImVec2& at, ImU32 ink, std::string_view text, float maxWidth);

/**
 * @brief Draw the heading of a section in a panel or popup.
 *
 * @param text The heading.
 */
inline void sectionLabel(const char* text) {
    EditorStyle::pushHeadingFont();
    ImGui::TextUnformatted(text);
    ImGui::PopFont();
}

/**
 * @brief Draw one line of text, cut in its middle when it is too wide (middleCut).
 *
 * @param text     An empty one draws "(unnamed)".
 * @param maxWidth The room for the line, in screen pixels.
 * @param dim      Whether to draw it in the disabled color.
 */
void clippedLine(const char* text, float maxWidth, bool dim);

/**
 * @brief The line that clippedLine would draw.
 *
 * @param text     An empty one gives "(unnamed)".
 * @param maxWidth The room for the line, in screen pixels.
 * @return The text, with "..." in its middle when it was cut.
 */
std::string elidedLine(const char* text, float maxWidth);

/// A text laid out in one or two lines. Each line points into the text itself.
struct TwoLines {
    const char* first     = nullptr;
    const char* firstEnd  = nullptr;
    const char* second    = nullptr;  ///< Null when one line is enough.
    const char* secondEnd = nullptr;
    bool        cut       = false;    ///< Whether the text did not fit, so "..." follows the second line.
    float       width     = 0.0f;     ///< The width of the wider line, with the "...", in pixels.
};

/**
 * @brief Lay out @p text in the current font, in two lines at most. The second is cut where it runs out of room.
 *
 * @param text Must live longer than the result, which points into it.
 * @param most The widest that a line may be, in pixels.
 * @return The lines.
 */
TwoLines twoLines(std::string_view text, float most);

/// Draw @p lines as text items, one under the other.
void textLines(const TwoLines& lines);

/// What groupedNumber writes.
struct NumberText {
    char buf[28] = {};
};

/// Write @p n with commas between its thousands, such as "2,464".
NumberText groupedNumber(uint64_t n);

/// What countText writes.
struct CountText {
    char buf[60] = {};
};

/// Write how much of @p total is @p done, such as "943 / 1,591".
CountText countText(uint64_t done, uint64_t total);

/**
 * @brief The most room that countText needs for any count up to @p total, in the current font.
 *
 * @param total The total of the count.
 * @return The width, in pixels.
 */
float countWidth(uint64_t total);

/**
 * @brief Draw an icon in a square at the cursor. It cannot be clicked.
 *
 * @param icon  The icon to draw.
 * @param size  The side of the square, in screen pixels.
 * @param color The icon's color.
 */
void inlineIcon(EditorIcon icon, float size, ImU32 color);

} // namespace Vkm::Engine
