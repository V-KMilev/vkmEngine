#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/ui_draw_data.h"
#include "ecs/component/ui/ui_rect.h"
#include "ecs/component/ui/ui_shape.h"
#include "ecs/component/ui/ui_text.h"

namespace Vkm::Engine {

class ResourceManager;

/// Where a quad or a block of text goes in a draw list.
struct UIPlace {
    UIRect rect;            ///< In screen pixels.
    UIRect clip;            ///< Only the part inside this is drawn, in screen pixels.
    float  scale   = 1.0f;  ///< How many screen pixels one reference pixel is.
    float  opacity = 1.0f;  ///< Multiplied by that of its parents.
};

/**
 * @brief The far corner that is returned when nothing was drawn.
 *
 * It is below every real corner, so a max() ignores it.
 */
glm::vec2 nothingDrawn();

/**
 * @brief Writes shapes and text into a UIDrawData, as quads and as the runs that draw them.
 *
 * A run joins the one before it when both have the same clip, and the same font atlas and picture as far as each uses one.
 */
class UIDrawWriter {
    public:
        UIDrawWriter() = default;
        ~UIDrawWriter() = default;

        UIDrawWriter(const UIDrawWriter& other) = delete;
        UIDrawWriter& operator=(const UIDrawWriter& other) = delete;

        UIDrawWriter(UIDrawWriter && other) = delete;
        UIDrawWriter& operator=(UIDrawWriter && other) = delete;

    public:
        /**
         * @brief Write one quad that fills the rect of @p place.
         *
         * @param out   The list to write to.
         * @param place Its scale applies to the sizes in @p shape.
         * @param color The color, or the one at the top edge when the shape has a gradient.
         * @param shape The corners, the border and the gradient, in reference pixels.
         * @param image The picture, which @p color tints; none for a plain shape.
         */
        void addShape(
            UIDrawData& out,
            const UIPlace& place,
            const glm::vec4& color,
            const UIShape& shape,
            TextureHandle image = {}
        );

        /**
         * @brief Write @p text into the rect of @p place, as one quad for each glyph, its shadow first.
         *
         * A font that is not loaded is named in the log, once, and its text is not drawn.
         *
         * @param out       The list to write to.
         * @param place     Its scale applies to the size of the text.
         * @param text      The text, with its font, size, colors and alignment.
         * @param resources Holds the loaded fonts.
         * @return The far corner of the text, down to the descent of its last line, or nothingDrawn().
         */
        glm::vec2 addText(
            UIDrawData& out,
            const UIPlace& place,
            const UIText& text,
            const ResourceManager& resources
        );

        /**
         * @brief How much room @p text takes along one axis, as addText() lays it out.
         *
         * @param text      The text, with its font and size.
         * @param axis      0 for its longest line, 1 for the height of all its lines.
         * @param scale     How many screen pixels one reference pixel is.
         * @param width     Where a wrapped line breaks, in screen pixels.
         * @param resources Holds the loaded fonts.
         * @return In screen pixels, 0 for a text that draws nothing.
         */
        float measure(
            const UIText& text,
            int axis,
            float scale,
            float width,
            const ResourceManager& resources
        );

    private:
        struct PlacedGlyph {
            const FontGlyph* glyph = nullptr;
            float            pen   = 0.0f;  ///< Where its origin is, in screen pixels from the start of the line.
        };

    private:
        /**
         * @brief The font that @p text is drawn in.
         *
         * @return Null when nothing is drawn: there are no words, or the font is not loaded, which the log says once.
         */
        FontHandle fontOf(const UIText& text, const ResourceManager& resources);

        /**
         * @brief Split @p text into the lines that are drawn, in m_lines.
         *
         * A wrapped line breaks at the last space that fits, or inside a word that is too long for a line of its own.
         *
         * @param text     The lines point into its words. A line also breaks at @p maxWidth while it wraps.
         * @param font     The font to measure with.
         * @param scale    How many screen pixels one pixel of the baked font is.
         * @param maxWidth The width of a line, in screen pixels.
         */
        void breakLines(const UIText& text, const FontAsset& font, float scale, float maxWidth);

        /// The height of the lines in m_lines, from the ascent of the first to the descent of the last, in screen pixels.
        float linesHeight(const FontAsset& font, float scale) const;

        /**
         * @brief Split one line at @p maxWidth, and add the parts to m_lines.
         *
         * @param line     The line, without a newline.
         * @param font     The font to measure with.
         * @param scale    How many screen pixels one pixel of the baked font is.
         * @param maxWidth The width of a line, in screen pixels.
         * @param capitals Whether it is measured in capitals.
         */
        void wrapLine(
            std::string_view line,
            const FontAsset& font,
            float scale,
            float maxWidth,
            bool capitals
        );

        /**
         * @brief Put the glyphs of @p line that have something to draw into m_placed, and find where the line starts.
         *
         * @param line  One line of the text.
         * @param font  The font to measure with.
         * @param scale How many screen pixels one pixel of the baked font is.
         * @param rect  The rect to align the line in, in screen pixels.
         * @param text  How the line is aligned, and whether in capitals.
         * @return The left edge of the line, rounded to a whole pixel.
         */
        float placeLine(
            std::string_view line,
            const FontAsset& font,
            float scale,
            const UIRect& rect,
            const UIText& text
        );

        /**
         * @brief Write the glyphs in m_placed as quads in @p color.
         *
         * @param out    The list to write to.
         * @param origin The left end of the line's baseline, in screen pixels.
         * @param offset Added to @p origin, for a shadow.
         * @param scale  How many screen pixels one pixel of the baked font is.
         * @param color  The color of the glyphs.
         * @return The far corner of the glyphs, or nothingDrawn().
         */
        glm::vec2 addGlyphs(
            UIDrawData& out,
            const glm::vec2& origin,
            const glm::vec2& offset,
            float scale,
            const glm::vec4& color
        ) const;

    private:
        std::vector<std::string_view> m_lines;         ///< Of the current text, pointing into its string.
        std::vector<PlacedGlyph>      m_placed;        ///< Of the current line.
        std::set<std::string>         m_missingFonts;  ///< The names warned of as not loaded.
};

} // namespace Vkm::Engine
