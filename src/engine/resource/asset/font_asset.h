#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "resource/resource.h"
#include "resource/handle.h"

namespace Vkm::Engine {

/**
 * @brief One glyph: where it lies in the atlas, and how it is laid out, in baked pixels. To draw at another size, multiply by requestedSize / pixelHeight.
 *
 * uvMin and uvMax are the corners of the glyph's cell in the atlas, from 0 to 1 with the origin at the top left.
 */
struct FontGlyph {
    glm::vec2 uvMin   = {0.0f, 0.0f};
    glm::vec2 uvMax   = {0.0f, 0.0f};
    glm::vec2 size    = {0.0f, 0.0f};
    glm::vec2 offset  = {0.0f, 0.0f};  ///< From the pen on the baseline to the quad's top left corner. A negative y is above the baseline.
    float     advance = 0.0f;          ///< How far the pen moves after this glyph.
};

/**
 * @brief How much closer together or further apart one pair of glyphs is set than their advances say. The pair is one number, left * FontAsset::GLYPH_COUNT + right, from the two glyph indices.
 */
struct KerningPair {
    uint32_t pair   = 0;
    float    adjust = 0.0f;  ///< Added to the left glyph's advance, in baked pixels. A negative one moves the pair closer.
};

/**
 * @brief A font, baked by the cook into a signed distance field (SDF) atlas. It covers printable ASCII, printable Latin-1 and MARKS.
 */
struct FontAsset : public Resource {
    static constexpr uint32_t ASCII_FIRST  = 0x20;  ///< Space.
    static constexpr uint32_t ASCII_LAST   = 0x7E;  ///< '~'.
    static constexpr uint32_t LATIN1_FIRST = 0xA0;  ///< No-break space.
    static constexpr uint32_t LATIN1_LAST  = 0xFF;  ///< y with diaeresis.

    static constexpr uint32_t MARKS[] = {
        0x2013,
        0x2014,
        0x2018,
        0x2019,
        0x201C,
        0x201D,
        0x2022,
        0x2026,
        0x20AC
    };  ///< Dashes, curly quotes, the bullet, the ellipsis and the euro sign, ascending.

    static constexpr uint32_t ASCII_COUNT  = ASCII_LAST - ASCII_FIRST + 1;
    static constexpr uint32_t LATIN1_COUNT = LATIN1_LAST - LATIN1_FIRST + 1;
    static constexpr uint32_t MARK_COUNT   = sizeof(MARKS) / sizeof(MARKS[0]);
    static constexpr uint32_t GLYPH_COUNT  = ASCII_COUNT + LATIN1_COUNT + MARK_COUNT;

    static constexpr uint32_t MIP_LEVELS = 5;  ///< How many levels of the atlas a renderer may sample, the full size included. The bake leaves 2^(MIP_LEVELS-1) texels between glyphs, so more levels would blend neighboring glyphs together.

    std::vector<uint8_t> atlasPixels;    ///< One byte a texel, atlasSize x atlasSize texels.
    uint32_t             atlasSize = 0;  ///< The atlas's side in texels.

    float pixelHeight = 0.0f;
    float ascent      = 0.0f;  ///< From the baseline to the top of the font, in baked pixels; positive.
    float descent     = 0.0f;  ///< From the baseline to the bottom of the font, in baked pixels; negative.

    float lineHeight  = 0.0f;  ///< From one baseline to the next, in baked pixels: the font's own ascent - descent + line gap.

    std::array<FontGlyph, GLYPH_COUNT> glyphs{};

    std::vector<KerningPair> kerning;  ///< Sorted by KerningPair::pair. A pair that needs no change is not listed.

    /**
     * @brief The index of a character in the glyph table.
     *
     * @param codepoint Any Unicode codepoint.
     * @return The index, or -1 when fonts are not baked with that character.
     */
    static constexpr int glyphIndex(char32_t codepoint) {
        if (codepoint >= ASCII_FIRST && codepoint <= ASCII_LAST) {
            return static_cast<int>(codepoint - ASCII_FIRST);
        }
        if (codepoint >= LATIN1_FIRST && codepoint <= LATIN1_LAST) {
            return static_cast<int>(ASCII_COUNT + codepoint - LATIN1_FIRST);
        }
        for (uint32_t i = 0; i < MARK_COUNT; ++i) {
            if (MARKS[i] == codepoint) return static_cast<int>(ASCII_COUNT + LATIN1_COUNT + i);
        }
        return -1;
    }

    /**
     * @brief The codepoint of a glyph, the inverse of glyphIndex().
     *
     * @param index A glyph index, below GLYPH_COUNT.
     * @return The character.
     */
    static constexpr char32_t codepointAt(uint32_t index) {
        if (index < ASCII_COUNT) return ASCII_FIRST + index;
        if (index < ASCII_COUNT + LATIN1_COUNT) return LATIN1_FIRST + index - ASCII_COUNT;
        return MARKS[index - ASCII_COUNT - LATIN1_COUNT];
    }

    /**
     * @brief The glyph for a character.
     *
     * @param codepoint Any Unicode codepoint.
     * @return The glyph, or nullptr when fonts are not baked with that character.
     */
    const FontGlyph* glyph(char32_t codepoint) const {
        const int index = glyphIndex(codepoint);
        return index < 0 ? nullptr : &glyphs[static_cast<size_t>(index)];
    }

    /**
     * @brief The kerning between two glyphs, in baked pixels.
     *
     * @param left  The index of the first glyph.
     * @param right The index of the glyph after it.
     * @return What to add to the first glyph's advance; 0 for a pair that the font does not kern.
     */
    float kern(int left, int right) const {
        const uint32_t pair = static_cast<uint32_t>(left) * GLYPH_COUNT + static_cast<uint32_t>(right);
        const auto found    = std::lower_bound(
            kerning.begin(),
            kerning.end(),
            pair,
            [](const KerningPair& entry, uint32_t key) { return entry.pair < key; }
        );
        return (found != kerning.end() && found->pair == pair) ? found->adjust : 0.0f;
    }
};

using FontHandle = Handle<FontAsset>;

/**
 * @brief Find why a font cannot be uploaded. The side of its atlas must be a power of two, large enough for every level of MIP_LEVELS, which also aligns each row to four bytes.
 *
 * @param font The font to check, with its atlas loaded.
 * @return The first fault found, or an empty string when there is none.
 */
inline std::string findFontFault(const FontAsset& font) {
    const uint32_t side     = font.atlasSize;
    const uint32_t smallest = 1u << (FontAsset::MIP_LEVELS - 1);
    const std::string sides = std::to_string(side);
    if (side < smallest || (side & (side - 1)) != 0) {
        return "its atlas is " + sides + " a side, not a power of two of " + std::to_string(smallest) + " up";
    }
    const size_t pixels = font.atlasPixels.size();
    if (pixels % side != 0 || pixels / side != side) {
        return std::to_string(pixels) + " atlas byte(s) are not " + sides + " squared";
    }
    return {};
}

} // namespace Vkm::Engine
