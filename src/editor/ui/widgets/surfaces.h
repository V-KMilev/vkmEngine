#pragma once

#include <algorithm>

#include <imgui.h>

#include "system/render/editor_render_hooks.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"

namespace Vkm::Engine {

/**
 * @brief Draw the heading of an empty panel.
 *
 * @param icon       For what the panel would show.
 * @param headline   What is missing, such as "No entity selected".
 * @param detail     How to get it.
 * @param actionRows How many rows of buttons the caller draws after this.
 */
void emptyStateHeading(EditorIcon icon, const char* headline, const char* detail, int actionRows);

/// Draw placeholders for the rows of a list in the space that is left, with a light crossing them (sheenMiddle).
void rowPlates();

/**
 * @brief Draw placeholders for tiles in the space that is left, with a light crossing them (sheenMiddle).
 *
 * @param face The side of a tile, in screen pixels.
 */
void tilePlates(float face);

/**
 * @brief Where the middle of the light that crosses a panel's placeholders stands.
 *
 * @param seconds A clock's reading. Every LoadingSystem::SHEEN_SECONDS the light crosses once, from wholly left of the panel to wholly right of it.
 * @param left    The panel's left edge, in screen pixels.
 * @param width   The panel's width.
 * @param reach   How far the light reaches to each side of its middle.
 * @return The middle's x, in screen pixels.
 */
float sheenMiddle(double seconds, float left, float width, float reach);

inline constexpr float FAINT_GLYPH = 0.30f;  ///< The alpha of a tile's icon while its picture is not ready.

/// What a tile shows: a picture, or an icon on a plain plate.
struct TileFace {
    GpuTextureId picture = 0;                   ///< 0 to show the icon.
    EditorIcon   glyph   = EditorIcon::None;
    ImVec4       tint    = EditorStyle::WHITE;  ///< Multiplies the picture's colors, or the color of the icon.
    const char*  badge   = nullptr;             ///< A short text in the tile's corner, or null for none.
};

/**
 * @brief Draw a square tile with an optional caption under it.
 *
 * Without a caption, the tile is ImGui's last item and allows overlap.
 *
 * @param id      Unique among the window's tiles.
 * @param face    What the tile shows.
 * @param edge    The tile's side, in screen pixels.
 * @param on      Draws a ring around the tile.
 * @param caption Cut to the tile's width, or null for none.
 * @return Whether the tile was clicked.
 */
bool tile(const char* id, const TileFace& face, float edge, bool on, const char* caption = nullptr);

/**
 * @brief How many tiles fit side by side in the width left.
 *
 * @param face The side of a tile, in screen pixels.
 * @return At least 1.
 */
int tileColumns(float face);

/**
 * @brief Lay out @p count tiles in rows that fill the width left.
 *
 * @param count The number of tiles.
 * @param face  The side of a tile, in screen pixels, without its caption.
 * @param draw  Draws the tile with the given index. Called in order, only for the rows on the screen.
 */
template <typename DrawTile>
void tileGrid(int count, float face, DrawTile&& draw) {
    const int cols = tileColumns(face);
    ImGuiListClipper clipper;
    clipper.Begin((count + cols - 1) / cols);
    while (clipper.Step()) {
        for (int line = clipper.DisplayStart; line < clipper.DisplayEnd; ++line) {
            const int last = std::min(count, (line + 1) * cols);
            for (int i = line * cols; i < last; ++i) {
                draw(i);
                if (i + 1 < last) ImGui::SameLine();
            }
        }
    }
}

/**
 * @brief Draw a small square field that shows a picture, or a plus while it is empty.
 *
 * @param id      Unique among the window's items.
 * @param picture The picture, or 0 for an empty slot.
 * @param side    The slot's side, in screen pixels.
 * @return Whether the slot was clicked. It is ImGui's last item when this returns.
 */
bool pictureSlot(const char* id, GpuTextureId picture, float side);

/**
 * @brief Draw the highlight behind a tab that is shown or under the pointer.
 *
 * Draw its label after this.
 *
 * @param dl    The draw list.
 * @param min   The tab's left end and the strip's top, in screen pixels.
 * @param max   The tab's right end and the strip's bottom.
 * @param shown Whether the tab is the one shown, or else the one under the pointer.
 */
void tabPill(ImDrawList* dl, ImVec2 min, ImVec2 max, bool shown);

/**
 * @brief Draw a ring in the accent color just outside something.
 *
 * @param dl       The draw list.
 * @param min      The top left of the thing to surround.
 * @param max      Its bottom right.
 * @param rounding Its corner radius, in screen pixels.
 */
void pickedRing(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding);

/**
 * @brief Draw a soft round glow that fades to nothing at its rim.
 *
 * @param dl     The draw list.
 * @param center Where it has the full @p color.
 * @param radius How far it reaches on each axis, in screen pixels.
 * @param color  The color at the center, alpha included.
 */
void glow(ImDrawList* dl, ImVec2 center, ImVec2 radius, const ImVec4& color);

/**
 * @brief Draw the engine's mark in a square.
 *
 * @param hooks Supplies the picture.
 * @param side  The side of the square, in screen pixels.
 * @return False when its image could not be read.
 */
bool drawEngineMark(EditorRenderHooks& hooks, float side);

} // namespace Vkm::Engine
