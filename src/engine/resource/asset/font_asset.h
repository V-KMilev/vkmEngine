#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "resource/resource.h"
#include "resource/handle.h"

namespace Vkm::Engine {

/**
 * @brief One glyph: where it lies in the atlas, and how it is laid out, in baked pixels.
 *
 * To draw at another size, multiply by requestedSize / pixelHeight.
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
 * @brief How much closer together or further apart one pair of glyphs is set than their advances say.
 *
 * The pair is one number, left * FontAsset::GLYPH_COUNT + right, from the two glyph indices.
 */
struct KerningPair {
    uint32_t pair   = 0;
    float    adjust = 0.0f;  ///< Added to the left glyph's advance, in baked pixels. A negative one moves the pair closer.
};

/// A run of codepoints, first and last included.
struct CodepointRange {
    char32_t first = 0;
    char32_t last  = 0;
};

/**
 * @brief A font, baked by the cook into a signed distance field (SDF) atlas.
 *
 * It covers the characters of RANGES.
 */
struct FontAsset : public Resource {
    /// The letters of Europe's national Latin alphabets and of Vietnamese, and the marks of their text, ascending.
    static constexpr CodepointRange RANGES[] = {
        {0x0020, 0x007E},  // Printable ASCII
        {0x00A0, 0x017F},  // Printable Latin-1 and Latin Extended-A
        {0x018F, 0x018F},  // Capital schwa, Azerbaijani
        {0x01A0, 0x01A1},  // O with horn, Vietnamese
        {0x01AF, 0x01B0},  // U with horn, Vietnamese
        {0x0218, 0x021B},  // S and T with comma below, Romanian
        {0x0259, 0x0259},  // Small schwa
        {0x1E80, 0x1E85},  // W with grave, acute and diaeresis, Welsh
        {0x1EA0, 0x1EF9},  // Letters with tone marks, Vietnamese
        {0x2013, 0x2014},  // Dashes
        {0x2018, 0x2019},  // Single quotes
        {0x201C, 0x201D},  // Double quotes
        {0x2022, 0x2022},  // Bullet
        {0x2026, 0x2026},  // Ellipsis
        {0x20AC, 0x20AC},  // Euro sign
    };

    static constexpr uint32_t GLYPH_COUNT = [] {
        uint32_t count = 0;
        for (const CodepointRange& range : RANGES) count += range.last - range.first + 1;
        return count;
    }();

    static constexpr uint32_t MIP_LEVELS = 5;  ///< How many levels of the atlas a renderer may sample, the full size included. The bake leaves 2^(MIP_LEVELS-1) texels between glyphs, so more levels would blend neighboring glyphs together.

    std::vector<uint8_t> atlasPixels;      ///< One byte a texel, row by row, atlasWidth x atlasHeight texels.
    uint32_t             atlasWidth  = 0;  ///< In texels.
    uint32_t             atlasHeight = 0;  ///< In texels.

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
        uint32_t before = 0;
        for (const CodepointRange& range : RANGES) {
            if (codepoint < range.first) return -1;
            if (codepoint <= range.last) return static_cast<int>(before + codepoint - range.first);
            before += range.last - range.first + 1;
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
        for (const CodepointRange& range : RANGES) {
            const uint32_t count = range.last - range.first + 1;
            if (index < count) return range.first + index;
            index -= count;
        }
        return 0;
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

static_assert(
    [] {
        char32_t next = 0;
        for (const CodepointRange& range : FontAsset::RANGES) {
            if (range.first < next || range.last < range.first) return false;
            next = range.last + 1;
        }
        return true;
    }(),
    "glyphIndex walks FontAsset::RANGES in order, each after the one before"
);

using FontHandle = Handle<FontAsset>;

/**
 * @brief Find why a font cannot be uploaded.
 *
 * Each side of its atlas must be a power of two, large enough for every level of MIP_LEVELS, which also aligns each row to four bytes.
 *
 * @param font The font to check, with its atlas loaded.
 * @return The first fault found, or an empty string when there is none.
 */
inline std::string findFontFault(const FontAsset& font) {
    const uint32_t smallest = 1u << (FontAsset::MIP_LEVELS - 1);
    const std::string size  = std::to_string(font.atlasWidth) + "x" + std::to_string(font.atlasHeight);
    for (const uint32_t side : {font.atlasWidth, font.atlasHeight}) {
        if (side < smallest || (side & (side - 1)) != 0) {
            const std::string least = std::to_string(smallest);
            return "its atlas is " + size + ", a side not a power of two of " + least + " up";
        }
    }
    const uint64_t texels = uint64_t{font.atlasWidth} * font.atlasHeight;
    if (font.atlasPixels.size() != texels) {
        return std::to_string(font.atlasPixels.size()) + " atlas byte(s) are not " + size;
    }
    return {};
}

} // namespace Vkm::Engine
