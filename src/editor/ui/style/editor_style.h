#pragma once

#include <cstdint>

#include <imgui.h>

#include "debug/draw/debug_palette.h"
#include "system/loading/loading_palette.h"

/**
 * @brief The editor's look.
 *
 * A `*_U32` color is packed for draw lists, an ImVec4 color is for widgets, and a size is in design pixels. A color that the loading screen shows too is LoadingPalette's, so the two match.
 */
namespace Vkm::Engine::EditorStyle {

/**
 * @brief The color of an axis (DebugPalette::AXES), packed for a draw list.
 *
 * @param axis  0, 1 or 2 for X, Y or Z.
 * @param alpha The packed alpha, 0 to 255.
 * @return The packed color.
 */
constexpr ImU32 axisU32(int axis, int alpha = 255) {
    const DebugPalette::Color c = DebugPalette::AXES[axis];
    return IM_COL32(c.r, c.g, c.b, alpha);
}

/// A DebugPalette color, packed for a draw list.
constexpr ImU32 paletteU32(DebugPalette::Color c) {
    return IM_COL32(c.r, c.g, c.b, c.a);
}

inline constexpr ImU32 AXIS_X_U32         = axisU32(0);
inline constexpr ImU32 AXIS_Y_U32         = axisU32(1);
inline constexpr ImU32 AXIS_Z_U32         = axisU32(2);
inline constexpr ImU32 HIGHLIGHT_U32      = paletteU32(DebugPalette::HIGHLIGHT);
inline constexpr ImU32 AXIS_X_FILL_U32    = axisU32(0, 50);
inline constexpr ImU32 AXIS_Y_FILL_U32    = axisU32(1, 50);
inline constexpr ImU32 AXIS_Z_FILL_U32    = axisU32(2, 50);
inline constexpr ImU32 HIGHLIGHT_FILL_U32 = paletteU32(DebugPalette::HIGHLIGHT.faded(60.0f / 255.0f));

/**
 * @brief An sRGB color from its hex code.
 *
 * @param hex   0xRRGGBB.
 * @param alpha Opacity, 0 to 1.
 * @return The widget color.
 */
constexpr ImVec4 hexColor(uint32_t hex, float alpha = 1.0f) {
    return ImVec4(
        static_cast<float>((hex >> 16) & 0xFF) / 255.0f,
        static_cast<float>((hex >> 8) & 0xFF) / 255.0f,
        static_cast<float>(hex & 0xFF) / 255.0f,
        alpha
    );
}

/// @p color with its alpha replaced.
constexpr ImVec4 faded(const ImVec4& color, float alpha) {
    return ImVec4(color.x, color.y, color.z, alpha);
}

// Surfaces, darkest first. Hovered and pressed are for what is raised on a panel, such as a button.
inline constexpr ImVec4 GAP     = hexColor(0x0A0B0D);
inline constexpr ImVec4 FIELD   = hexColor(0x0C0D10);
inline constexpr ImVec4 PANEL   = hexColor(0x141519);
inline constexpr ImVec4 MENU    = hexColor(0x1A1B21);
inline constexpr ImVec4 RAISED  = hexColor(LoadingPalette::RAISED);
inline constexpr ImVec4 HOVERED = hexColor(0x282A31);
inline constexpr ImVec4 PRESSED = hexColor(0x30323A);

inline constexpr ImVec4 CLEAR     = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);
inline constexpr ImVec4 WHITE     = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
inline constexpr ImVec4 SHADOW    = ImVec4(0.0f, 0.0f, 0.0f, 1.0f);
inline constexpr ImU32  CLEAR_U32 = IM_COL32_BLACK_TRANS;
inline constexpr ImU32  WHITE_U32 = IM_COL32_WHITE;

// Thin lines. The strong one is for what floats over something else.
inline constexpr ImVec4 HAIRLINE        = hexColor(0xFFECDC, 0.07f);
inline constexpr ImVec4 HAIRLINE_STRONG = hexColor(0xFFECDC, 0.12f);
inline constexpr ImVec4 SWITCH_EDGE     = hexColor(0xFFECDC, 0.24f);  ///< The edge of a checkbox or a toggle chip that is off.
inline constexpr ImVec4 PLATE           = hexColor(0xFFECDC, 0.06f);  ///< The placeholder for a row or a tile while a world opens.
inline constexpr ImVec4 SHEEN           = hexColor(0xFFECDC, 0.07f);  ///< The light that crosses the placeholders, at its middle.

// Text, strongest first: a value or a title, a name in a list, the label of a row, a hint.
inline constexpr ImVec4 TEXT           = hexColor(LoadingPalette::TEXT);
inline constexpr ImVec4 TEXT_NAME      = hexColor(0xE6E0D8);
inline constexpr ImVec4 TEXT_LABEL     = hexColor(LoadingPalette::TEXT_LABEL);
inline constexpr ImVec4 TEXT_SECONDARY = hexColor(LoadingPalette::TEXT_SECONDARY);

// Marks what is selected or on. A kind of thing is told by its icon, never by a color.
inline constexpr ImVec4 ACCENT      = hexColor(LoadingPalette::ACCENT);
inline constexpr ImVec4 ACCENT_HOV  = hexColor(0xF3B48C);
inline constexpr ImVec4 ACCENT_TINT = faded(ACCENT, 0.18f);
inline constexpr ImVec4 ACCENT_INK  = hexColor(0x1B0E07);         ///< A tick or text on a solid accent color.
inline constexpr ImVec4 ACCENT_WARM = hexColor(0xE67A4E, 0.45f);  ///< The right end of a slider's filled part.

// For what is drawn over the 3D view.
inline constexpr ImVec4 OVERLAY_BG   = faded(GAP, 0.85f);
inline constexpr ImVec4 OVERLAY_EDGE = HAIRLINE_STRONG;

// Danger is for a failure or something destructive, warning for a possible surprise, session for a running play session.
inline constexpr ImVec4 DANGER     = hexColor(0xE5566B);
inline constexpr ImVec4 DANGER_HOV = hexColor(0xEE7F90);
inline constexpr ImVec4 WARNING    = hexColor(0xF2C44E);
inline constexpr ImVec4 SUCCESS    = hexColor(0x6FCB83);
inline constexpr ImVec4 SESSION    = hexColor(0x6FCB83);

// ImGui counts a font size from ascent to descent, which is 1.3 of the em in Geist.
inline constexpr float REFERENCE_FONT_SIZE = 17.0f;  ///< Body text, and the size that the fonts load at.
inline constexpr float CAPTION_FONT_SIZE   = 15.0f;  ///< A fact under a row, a hint, a count, or the key beside a menu item.
inline constexpr float TITLE_FONT_SIZE     = 22.0f;  ///< The headline of an empty panel, the name of a settings page, and the start screen.

inline constexpr float TEXT_INK = 1.25f;  ///< What the letters' coverage is multiplied by, so text draws fuller than the font.

// Sizes, in design pixels. Pass one through px() to get screen pixels.
inline constexpr float FIELD_HEIGHT    = 26.0f;  ///< A button and a combo too.
inline constexpr float TIGHT           = 4.0f;   ///< Between two rows of fields, the fields of one value, or an icon and its text.
inline constexpr float LIST_ROW        = 26.0f;  ///< In the Hierarchy, a rail or a picker.
inline constexpr float CARD_HEADER     = 28.0f;
inline constexpr float TAB_STRIP       = 38.0f;  ///< A docked panel's tab strip, and a floating window's title bar.
inline constexpr float TOP_BAR         = 40.0f;
inline constexpr float STATUS_BAR      = 26.0f;
inline constexpr float TITLE_INSET     = 16.0f;  ///< From a panel's edge to its title, or to the label of its first tab.
inline constexpr float INDENT          = 16.0f;  ///< One level of a tree or a fold.
inline constexpr float PAD             = 8.0f;   ///< Inside a control, and between two that belong together.
inline constexpr float GUTTER          = 12.0f;  ///< Inside a panel, and between two groups.
inline constexpr float ISLAND_GAP      = 6.0f;   ///< Between two docked panels, and from a panel to the window's edge.
inline constexpr float ROW_INSET       = 6.0f;   ///< From a panel's edge to the highlight of a selected row.
inline constexpr float RADIUS_ISLAND   = 10.0f;  ///< A docked panel, a floating window and a dialog.
inline constexpr float RADIUS_POPUP    = 8.0f;   ///< A menu, a combo's list and a tooltip.
inline constexpr float RADIUS_BUTTON   = 7.0f;   ///< The top bar's Build button, and a tab's highlight.
inline constexpr float RADIUS_FIELD    = 6.0f;   ///< A field, a button and a row's highlight.
inline constexpr float RADIUS_STRIP    = 11.0f;  ///< A strip of tools over the view.
inline constexpr float WARM_SPAN       = 28.0f;  ///< Where a slider's tint turns into ACCENT_WARM.
inline constexpr float MARK_LINE       = 1.5f;   ///< A line that marks something, such as a playhead or a curve.
inline constexpr float RULE_LINE       = 2.0f;   ///< A line that shows a place or an amount, such as where a drop lands.

inline constexpr float ZOOM_STEP = 1.2f;  ///< What a notch of the wheel multiplies the size of a picture by.

inline constexpr float SHEEN_WIDE = 160.0f;  ///< The width of the light that crosses a panel's placeholders, from where it starts to where it ends.

inline constexpr float DIALOG_WIDTH      = 440.0f;
inline constexpr float PICKER_WIDTH      = 560.0f;
inline constexpr float PICKER_HEIGHT     = 400.0f;  ///< What a picker opens with.
inline constexpr float PICKER_MIN_HEIGHT = 260.0f;

inline constexpr float LEAST_PICTURE = 8.0f;  ///< A preview or a texture that would be smaller on either side is not drawn.

inline constexpr float TILE = 84.0f;  ///< A picker's tiles always have this size. The Assets window starts with it.

inline constexpr float TOAST_WIDTH = 420.0f;  ///< Text that needs more than two lines of this width is cut.

inline constexpr float RAIL_WIDTH = 150.0f;  ///< The list at the left of the Assets window, of a settings window, and of what Create and Add Component open.

inline constexpr float SEARCH_WIDTH = 220.0f;  ///< In the toolbar of the Assets window and of the Console.

inline constexpr float SETTINGS_WIDTH  = 720.0f;
inline constexpr float SETTINGS_HEIGHT = 520.0f;

/**
 * @brief The font for card titles, section headings and dialog titles.
 *
 * @return The font, or null when it is not loaded. ImGui then keeps the text font.
 */
ImFont* headingFont();

/**
 * @brief Set the font that headingFont returns.
 *
 * @param font The loaded heading font, or null.
 */
void setHeadingFont(ImFont* font);

/**
 * @brief The font for text that is laid out by its columns, such as a compiler's output: its letters are all equally wide.
 *
 * @return The font, or null when it is not loaded. ImGui then keeps the text font.
 */
ImFont* codeFont();

/**
 * @brief Set the font that codeFont returns.
 *
 * @param font The loaded code font, or null.
 */
void setCodeFont(ImFont* font);

/// Draw the text that follows as a caption, until ImGui::PopFont.
inline void pushCaptionFont() { ImGui::PushFont(nullptr, CAPTION_FONT_SIZE); }

/// Draw the text that follows as a heading, at the current size, until ImGui::PopFont.
inline void pushHeadingFont() { ImGui::PushFont(headingFont(), 0.0f); }

/// Draw the text that follows as a title, until ImGui::PopFont.
inline void pushTitleFont() { ImGui::PushFont(headingFont(), TITLE_FONT_SIZE); }

/// Draw the text that follows in the code font, at the current size, until ImGui::PopFont.
inline void pushCodeFont() { ImGui::PushFont(codeFont(), 0.0f); }

/// Screen pixels for one design pixel, not rounded: the display's scale times the user's UI Scale.
inline float designScale() {
    const ImGuiStyle& style = ImGui::GetStyle();
    return style.FontScaleMain * style.FontScaleDpi;
}

/**
 * @brief Convert design pixels to screen pixels.
 *
 * @param units A length in design pixels.
 * @return Screen pixels, rounded to a whole number.
 */
inline float px(float units) {
    // Text at a fraction of a pixel is blurred.
    return static_cast<float>(static_cast<int>(units * designScale() + 0.5f));
}

/**
 * @brief The width of the label column for a row that starts at the cursor.
 *
 * @return Screen pixels.
 */
inline float labelWidth() {
    const float share = ImGui::GetContentRegionAvail().x * 0.4f;
    return share < px(80.0f) ? px(80.0f) : share > px(136.0f) ? px(136.0f) : share;
}

/// What a window is: the frame behind the panels, or a panel.
enum class Surface { Frame, Panel };

/**
 * @brief Set the background of the window that begins next.
 *
 * Call popSurface() right after the Begin, or a popup opened inside takes this color too.
 *
 * @param surface What kind of surface the window is.
 */
void pushSurface(Surface surface);
void popSurface();

/// The vertical frame padding, in screen pixels, that makes a frame, a title bar or a menu bar @p height design pixels high.
inline float paddingFor(float height) { return (px(height) - ImGui::GetFontSize()) * 0.5f; }

/**
 * @brief Draw the buttons that follow filled with @p tone, with dark text, until popFilledButton().
 *
 * @param tone  The fill color: the accent, or the danger color for something that cannot be undone.
 * @param hover The fill color under the pointer.
 */
void pushFilledButton(const ImVec4& tone, const ImVec4& hover);
void popFilledButton();

/**
 * @brief Give the window that begins next the editor's title bar.
 *
 * Call it after pushSurface, whose color it reads, and popTitleBar() right after the Begin.
 */
void pushTitleBar();
void popTitleBar();

} // namespace Vkm::Engine::EditorStyle

namespace Vkm::Engine {

/**
 * @brief Apply the editor's theme to the current ImGui context.
 *
 * @param scale The display's content scale times the user's UI Scale.
 */
void applyEditorTheme(float scale);

} // namespace Vkm::Engine
