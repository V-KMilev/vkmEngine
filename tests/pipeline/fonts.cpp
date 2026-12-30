// The UI's fonts, as the cook bakes them.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "base/utf8.h"
#include "cook/cook.h"
#include "cook/font/font_bake.h"
#include "io/asset/asset_folder.h"
#include "resource/asset/font_asset.h"
#include "system/ui/text_layout.h"
#include "ui/style/editor_fonts.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/projects.h"
#include "harness/scratch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

namespace {

// A glyph's cell in the atlas, in texels.
struct Cell {
    glm::ivec2 low;
    glm::ivec2 high;
};

Cell cellOf(const FontAsset& font, const FontGlyph& glyph) {
    const glm::vec2 side(font.atlasWidth, font.atlasHeight);
    return {glm::ivec2(glyph.uvMin * side + 0.5f), glm::ivec2(glyph.uvMax * side + 0.5f)};
}

uint8_t fieldAt(const FontAsset& font, int x, int y) {
    return font.atlasPixels[static_cast<size_t>(y) * font.atlasWidth + static_cast<size_t>(x)];
}

// Where a glyph's ink starts and ends across, in baked pixels from the pen.
glm::vec2 inkAcross(const FontAsset& font, const FontGlyph& glyph) {
    const Cell cell = cellOf(font, glyph);
    glm::vec2 ink(glyph.size.x, 0.0f);
    for (int y = cell.low.y; y < cell.high.y; ++y) {
        for (int x = cell.low.x; x < cell.high.x; ++x) {
            if (fieldAt(font, x, y) < 128) continue;
            ink.x = std::min(ink.x, static_cast<float>(x - cell.low.x));
            ink.y = std::max(ink.y, static_cast<float>(x - cell.low.x + 1));
        }
    }
    return ink + glyph.offset.x;
}

} // namespace

TEST("a font bakes every glyph in a place of its own, and text is as wide as its letters and their kerning, past Latin-1 too") {
    FontAsset   font;
    std::string why;
    REQUIRE(Cook::bakeFont(engineFont(), font, why));
    CHECK(why.empty());
    CHECK(font.pixelHeight == Cook::FONT_BAKE_PIXELS);
    CHECK(findFontFault(font).empty());
    CHECK((font.atlasWidth == font.atlasHeight || font.atlasWidth == 2 * font.atlasHeight));
    CHECK(font.ascent > 0.0f);
    CHECK(font.descent < 0.0f);
    CHECK(font.lineHeight >= font.ascent - font.descent);

    std::vector<Cell> cells;
    for (const char c : std::string("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.,:!?")) {
        const FontGlyph* glyph = font.glyph(static_cast<char32_t>(c));
        REQUIRE(glyph);
        CHECK(glyph->advance > 0.0f);
        CHECK(glyph->size.x > 0.0f);
        CHECK(glyph->uvMin.x >= 0.0f);
        CHECK(glyph->uvMax.y <= 1.0f);
        const Cell cell = cellOf(font, *glyph);
        cells.push_back(cell);
        // The middle of an 'l' is ink, and a corner of its cell is not.
        if (c == 'l') {
            CHECK(fieldAt(font, (cell.low.x + cell.high.x) / 2, (cell.low.y + cell.high.y) / 2) > 128);
            CHECK(fieldAt(font, cell.low.x, cell.low.y) < 128);
        }
    }
    const int gutter = 1 << (FontAsset::MIP_LEVELS - 1);
    int touching     = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        for (size_t j = i + 1; j < cells.size(); ++j) {
            const Cell& a    = cells[i];
            const Cell& b    = cells[j];
            const bool apart = a.high.x + gutter <= b.low.x || b.high.x + gutter <= a.low.x
                || a.high.y + gutter <= b.low.y || b.high.y + gutter <= a.low.y;
            touching += !apart;
        }
    }
    CHECK(touching == 0);

    CHECK(font.kern(FontAsset::glyphIndex(U'A'), FontAsset::glyphIndex(U'V')) < 0.0f);
    CHECK(std::is_sorted(
        font.kerning.begin(),
        font.kerning.end(),
        [](const KerningPair& l, const KerningPair& r) { return l.pair < r.pair; }
    ));
    // A composer's name, and letters of Latin Extended-A, Romanian and Azerbaijani.
    for (const std::string text : {"", "AV", "S\u01A1n Nguy\u1EC5n", "\u0141\u00F3d\u017A \u0218tef\u0103n \u018Fliyev"}) {
        std::printf("  '%s'\n", text.c_str());
        float width    = 0.0f;
        int   previous = -1;
        for (size_t at = 0; at < text.size();) {
            const char32_t letter = Utf8::next(text, at);
            const int index = FontAsset::glyphIndex(letter);
            REQUIRE(index >= 0);
            const FontGlyph& glyph = font.glyphs[static_cast<size_t>(index)];
            CHECK(glyph.advance > 0.0f);
            CHECK((letter == U' ' || glyph.size.x > 0.0f));
            width   += (previous >= 0 ? font.kern(previous, index) : 0.0f) + glyph.advance;
            previous = index;
        }
        CHECK_NEAR(measureText(font, text, font.pixelHeight, false), width, 1e-3f);
    }
    const float once  = measureText(font, "AV", font.pixelHeight, false);
    const float twice = measureText(font, "AV", 2.0f * font.pixelHeight, false);
    CHECK_NEAR(twice, 2.0f * once, 1e-3f);
    // A dash keeps to its own advance.
    for (const char32_t dash : {U'\u2013', U'\u2014'}) {
        const FontGlyph& glyph = *font.glyph(dash);
        const glm::vec2  ink   = inkAcross(font, glyph);
        CHECK(ink.x > 0.0f);
        CHECK(ink.y < glyph.advance);
    }
}

TEST("a file that is no whole font does not cook, and says why, before anything reads past its end") {
    const fs::path root     = openCookingProject();
    const std::string whole = readText(engineFont());
    REQUIRE(!whole.empty());
    // A collection whose one font starts past its end.
    std::string collection = "ttcf";
    for (const uint32_t word : {0x00010000u, 1u, 0x7ffffff0u}) {
        for (int shift = 24; shift >= 0; shift -= 8) collection += static_cast<char>((word >> shift) & 0xffu);
    }
    writeText(root / "broken.ttf", "not a font at all");
    writeText(root / "listed.ttf", whole.substr(0, 20));  // inside its list of tables
    writeText(root / "collection.ttc", collection);
    const std::pair<const char*, std::string> files[] = {
        {"missing.ttf", "could not be read"},
        {"broken.ttf", "is not a font file"},
        {"listed.ttf", "is cut short"},
        {"collection.ttc", "is cut short"},
    };
    for (const auto& [file, said] : files) {
        FontAsset   font;
        std::string why;
        CHECK(!Cook::bakeFont(root / file, font, why));
        CHECK(why.substr(0, said.size()) == said);
    }

    writeText(root / "assets/half.ttf", whole.substr(0, whole.size() / 2));
    CHECK(!Cook::cookFile(AssetFolder::project(), "assets/half.ttf"));
    CHECK(countInLog("is cut short") == 1);
}

TEST("a font whose glyphs are parts of themselves bakes them blank, also where its table of places cuts them short") {
    const fs::path root = openProject();
    for (const bool cut : {false, true}) {
        std::string file = readText(engineFont());
        const auto  byte  = [&](size_t at) { return static_cast<size_t>(static_cast<uint8_t>(file[at])); };
        const auto  word  = [&](size_t at) { return byte(at) << 8 | byte(at + 1); };
        const auto write = [&](size_t at, size_t value) {
            file[at]     = static_cast<char>(value >> 8);
            file[at + 1] = static_cast<char>(value);
        };
        // The list of tables is at the front of the file.
        const auto table = [&](const char* tag) {
            const size_t record = file.find(tag);
            return word(record + 8) << 16 | word(record + 10);
        };
        const size_t loca   = table("loca");
        const size_t glyf   = table("glyf");
        const size_t glyphs = word(table("maxp") + 4);
        REQUIRE(word(table("head") + 50) == 0u);  // Its places are in units of two bytes.

        constexpr size_t COMPOSITE = 16;  // No box, then one part: its flags, its glyph and its offset.
        for (size_t glyph = 0; glyph < glyphs; glyph += cut ? 2 : 1) {
            const size_t place = loca + 2 * glyph;
            const size_t start = glyf + 2 * word(place);
            if (glyf + 2 * word(place + 2) < start + COMPOSITE) continue;
            std::fill_n(file.begin() + static_cast<ptrdiff_t>(start), COMPOSITE, '\0');
            write(start, 0xFFFF);
            write(start + 10, 0x0002);
            write(start + 12, glyph);
            if (cut) write(place + 2, word(place) + 1);
        }
        writeText(root / "looping.ttf", file);

        FontAsset   font;
        std::string why;
        REQUIRE(Cook::bakeFont(root / "looping.ttf", font, why));
        const FontGlyph& letter = *font.glyph(U'A');
        CHECK(letter.advance > 0.0f);
        CHECK(letter.size == glm::vec2(0.0f));
    }
}

TEST("every glyph's field fades out inside its own cell, and one the file lacks bakes blank") {
    const fs::path icons = editorFontFile("lucide.ttf");
    for (const fs::path& file : {engineFont(), icons}) {
        FontAsset   font;
        std::string why;
        REQUIRE(Cook::bakeFont(file, font, why));
        int inked = 0;
        for (const FontGlyph& glyph : font.glyphs) {
            if (glyph.size.x <= 0.0f) continue;
            ++inked;
            const Cell cell = cellOf(font, glyph);
            int edge = 0;
            for (int x = cell.low.x; x < cell.high.x; ++x) {
                edge += fieldAt(font, x, cell.low.y) >= 128;
                edge += fieldAt(font, x, cell.high.y - 1) >= 128;
            }
            for (int y = cell.low.y; y < cell.high.y; ++y) {
                edge += fieldAt(font, cell.low.x, y) >= 128;
                edge += fieldAt(font, cell.high.x - 1, y) >= 128;
            }
            CHECK(edge == 0);
        }
        CHECK(inked > 0);
    }

    // The icons' font has no capitals.
    FontAsset   iconFont;
    std::string why;
    REQUIRE(Cook::bakeFont(icons, iconFont, why));
    const FontGlyph& missing = *iconFont.glyph(U'A');
    CHECK(missing.advance == 0.0f);
    CHECK(missing.size == glm::vec2(0.0f));
}
