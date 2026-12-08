#pragma once

#include <imgui.h>

#include "ui/style/editor_style.h"

/// The strips that float over the viewport: their sizes and their frame.
namespace Vkm::Engine::OverlayStrip {

inline constexpr float BUTTON = 30.0f;  ///< The side of an icon button, in design pixels.
inline constexpr float PAD    = 5.0f;   ///< Inside a strip, in design pixels.

/// BUTTON in screen pixels.
inline float button()   { return EditorStyle::px(BUTTON); }
/// PAD in screen pixels.
inline float pad()      { return EditorStyle::px(PAD); }
/// The space between two buttons, in screen pixels.
inline float gap()      { return EditorStyle::px(EditorStyle::TIGHT); }
/// The space between two groups of buttons, in screen pixels.
inline float groupGap() { return EditorStyle::px(EditorStyle::GUTTER); }
/// The distance between a strip and the edge of the viewport, in screen pixels.
inline float inset()    { return EditorStyle::px(EditorStyle::GUTTER); }
/// The radius of a strip's corners, in screen pixels.
inline float rounding() { return EditorStyle::px(EditorStyle::RADIUS_STRIP); }

/**
 * @brief What a strip adds to its buttons on each axis: the padding and the border, on both sides.
 *
 * ImGui's style holds the border scaled already, so it does not go through px().
 *
 * @return In screen pixels.
 */
inline float chrome() {
    return pad() * 2.0f + ImGui::GetStyle().ChildBorderSize * 2.0f;
}

/// The outer width of a column, in screen pixels.
inline float columnWidth() { return button() + chrome(); }

/// The edge of the view that a column is placed along.
enum class Edge { Left, Right };

/**
 * @brief Begin a column of icon buttons along an edge of the view.
 *
 * Call end() after it, whatever this returns.
 *
 * @param id   The ImGui id.
 * @param edge The edge of the current window, which is the view's.
 * @return Whether the contents are to be drawn.
 */
bool beginColumn(const char* id, Edge edge);

/// End the column that beginColumn() began.
void end();

} // namespace Vkm::Engine::OverlayStrip
