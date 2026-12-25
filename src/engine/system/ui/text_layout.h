#pragma once

#include <cstddef>
#include <string_view>

#include "base/utf8.h"
#include "resource/asset/font_asset.h"

namespace Vkm::Engine {

/**
 * @brief Go through one line of UTF-8 @p text glyph by glyph, with kerning.
 *
 * A character that the font does not have is skipped.
 *
 * @tparam Visit Callable as `bool(std::size_t byteOffset, const FontGlyph&, float penX)`.
 * @param font     Gives the glyphs and the kerning.
 * @param text     One line. A newline is no special character.
 * @param scale    How many output units one pixel of the baked font is.
 * @param capitals Whether each letter is drawn as its capital (Utf8::capitals). The two glyphs of the sharp s share its byte offset.
 * @param visit    Called for each glyph that the font has. False stops the walk before this glyph.
 * @return Where the pen is at the end: the width of the line, unless @p visit stopped the walk.
 */
template <typename Visit>
float walkGlyphs(const FontAsset& font, std::string_view text, float scale, bool capitals, Visit&& visit) {
    float pen = 0.0f;
    int previous = -1;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t start = at;
        char32_t drawn[2] = {Utf8::next(text, at), 0};
        const int count = capitals ? Utf8::capitals(drawn[0], drawn) : 1;
        for (int n = 0; n < count; ++n) {
            const int index = FontAsset::glyphIndex(drawn[n]);
            if (index < 0) {
                previous = -1;
                continue;
            }
            if (previous >= 0) pen += font.kern(previous, index) * scale;

            const FontGlyph& glyph = font.glyphs[static_cast<std::size_t>(index)];
            if (!visit(start, glyph, pen)) return pen;
            pen     += glyph.advance * scale;
            previous = index;
        }
    }
    return pen;
}

/**
 * @brief The width of @p text on one line at @p pixelSize, as the UI's layout measures it.
 *
 * @param font      The font that the UIText uses.
 * @param text      One line of UTF-8.
 * @param pixelSize As in UIText::pixelSize.
 * @param capitals  As in UIText::capitals.
 * @return In the same units as @p pixelSize.
 */
inline float measureText(const FontAsset& font, std::string_view text, float pixelSize, bool capitals) {
    if (font.pixelHeight <= 0.0f) return 0.0f;
    return walkGlyphs(
        font,
        text,
        pixelSize / font.pixelHeight,
        capitals,
        [](std::size_t, const FontGlyph&, float) { return true; }
    );
}

} // namespace Vkm::Engine
