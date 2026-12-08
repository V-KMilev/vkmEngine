// The UI's fonts, as the cook bakes them.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "base/utf8.h"
#include "cook/cook.h"
#include "cook/font/font_bake.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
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

TEST("a font file bakes at one height, every glyph in a place of its own, and measures text with the face's kerning") {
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

    struct Cell {
        int x0, y0, x1, y1;
    };
    std::vector<Cell> cells;
    for (const char c : std::string("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.,:!?")) {
        const FontGlyph* glyph = font.glyph(static_cast<char32_t>(c));
        REQUIRE(glyph);
        CHECK(glyph->advance > 0.0f);
        CHECK(glyph->size.x > 0.0f);
        CHECK(glyph->uvMin.x >= 0.0f);
        CHECK(glyph->uvMax.y <= 1.0f);
        const glm::vec2 side(font.atlasWidth, font.atlasHeight);
        const auto texel = [&](glm::vec2 uv) { return glm::ivec2(uv * side + 0.5f); };
        const glm::ivec2 low  = texel(glyph->uvMin);
        const glm::ivec2 high = texel(glyph->uvMax);
        cells.push_back({low.x, low.y, high.x, high.y});
        // The middle of an 'l' is ink, and a corner of its cell is not.
        if (c == 'l') {
            const Cell& cell = cells.back();
            const auto at = [&](int x, int y) {
                return font.atlasPixels[static_cast<size_t>(y) * font.atlasWidth + static_cast<size_t>(x)];
            };
            CHECK(at((cell.x0 + cell.x1) / 2, (cell.y0 + cell.y1) / 2) > 128);
            CHECK(at(cell.x0, cell.y0) < 128);
        }
    }
    const int gutter = 1 << (FontAsset::MIP_LEVELS - 1);
    int touching     = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        for (size_t j = i + 1; j < cells.size(); ++j) {
            const Cell& a    = cells[i];
            const Cell& b    = cells[j];
            const bool apart = a.x1 + gutter <= b.x0 || b.x1 + gutter <= a.x0 || a.y1 + gutter <= b.y0
                || b.y1 + gutter <= a.y0;
            touching += !apart;
        }
    }
    CHECK(touching == 0);

    const int a = FontAsset::glyphIndex(U'A');
    const int v = FontAsset::glyphIndex(U'V');
    CHECK(font.kern(a, v) < 0.0f);
    CHECK(std::is_sorted(
        font.kerning.begin(),
        font.kerning.end(),
        [](const KerningPair& l, const KerningPair& r) { return l.pair < r.pair; }
    ));
    const float apart = font.glyph(U'A')->advance + font.glyph(U'V')->advance;
    const float baked = font.pixelHeight;
    const float twoAV = measureText(font, "AV", 2.0f * baked, false);
    CHECK_NEAR(measureText(font, "AV", baked, false), apart + font.kern(a, v), 1e-3f);
    CHECK_NEAR(twoAV, 2.0f * measureText(font, "AV", baked, false), 1e-3f);
    CHECK(measureText(font, "", baked, false) == 0.0f);
}

TEST("a file that is no font does not bake, and says why") {
    const fs::path root = openProject();
    writeText(root / "broken.ttf", "not a font at all");
    FontAsset   font;
    std::string why;
    CHECK(!Cook::bakeFont(root / "missing.ttf", font, why));
    CHECK(why == "could not be read");
    CHECK(!Cook::bakeFont(root / "broken.ttf", font, why));
    CHECK(why == "is not a font file");
}

TEST("a font file cut short does not cook, and says why, before anything reads past its end") {
    const fs::path root     = openCookingProject();
    const std::string whole = readText(engineFont());
    const std::string half  = "assets/fonts/half.ttf";
    REQUIRE(!whole.empty());
    writeText(root / half, whole.substr(0, whole.size() / 2));
    CHECK(!Cook::cookFile(AssetFolder::project(), half));
    CHECK(countInLog("is cut short") == 1);

    // Cut inside its list of tables, and a collection whose one font starts past its end.
    std::string collection = "ttcf";
    for (const uint32_t word : {0x00010000u, 1u, 0x7ffffff0u}) {
        for (int shift = 24; shift >= 0; shift -= 8) collection += static_cast<char>((word >> shift) & 0xffu);
    }
    writeText(root / "listed.ttf", whole.substr(0, 20));
    writeText(root / "collection.ttc", collection);
    for (const char* cut : {"listed.ttf", "collection.ttc"}) {
        FontAsset   font;
        std::string why;
        CHECK(!Cook::bakeFont(root / cut, font, why));
        CHECK(why.rfind("is cut short", 0) == 0);
    }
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

TEST("a font file cooks to a font row, and its cooked file reads back the bake: metrics, glyphs, kerning and atlas") {
    const fs::path root     = openCookingProject();
    const std::string title = "assets/fonts/title.ttf";
    addProjectFont(root, title);
    CHECK(AssetName::kindOf(title) == AssetType::Font);
    CHECK(AssetName::kindOf("assets/fonts/Title.OTF") == AssetType::Font);

    AssetFolder& folder = AssetFolder::project();
    REQUIRE(Cook::cookFile(folder, title));
    const std::optional<TableRow> row = folder.find(title, "");
    REQUIRE(row);
    CHECK(row->kind == AssetType::Font);

    FontAsset cooked;
    REQUIRE(AssetCook::readFont(folder.cookedFile(row->cooked), cooked));
    FontAsset   baked;
    std::string why;
    REQUIRE(Cook::bakeFont(root / title, baked, why));
    CHECK(cooked.pixelHeight == baked.pixelHeight);
    CHECK(cooked.ascent == baked.ascent);
    CHECK(cooked.descent == baked.descent);
    CHECK(cooked.lineHeight == baked.lineHeight);
    CHECK(cooked.atlasWidth == baked.atlasWidth);
    CHECK(cooked.atlasHeight == baked.atlasHeight);
    CHECK(cooked.atlasPixels == baked.atlasPixels);
    CHECK(std::memcmp(cooked.glyphs.data(), baked.glyphs.data(), sizeof(baked.glyphs)) == 0);
    REQUIRE(cooked.kerning.size() == baked.kerning.size());
    for (size_t i = 0; i < baked.kerning.size(); ++i) {
        CHECK(cooked.kerning[i].pair == baked.kerning[i].pair);
        CHECK(cooked.kerning[i].adjust == baked.kerning[i].adjust);
    }
}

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

TEST("a name credited in letters past Latin-1 lays out whole, each letter inked, and a dash keeps to its own advance") {
    FontAsset   font;
    std::string why;
    REQUIRE(Cook::bakeFont(engineFont(), font, why));

    // A composer's name, and letters of Latin Extended-A, Romanian and Azerbaijani.
    const std::string names[] = {"S\u01A1n Nguy\u1EC5n", "\u0141\u00F3d\u017A \u0218tef\u0103n \u018Fliyev"};
    for (const std::string& name : names) {
        float width    = 0.0f;
        int   previous = -1;
        for (size_t at = 0; at < name.size();) {
            const char32_t letter = Utf8::next(name, at);
            const int index = FontAsset::glyphIndex(letter);
            REQUIRE(index >= 0);
            const FontGlyph& glyph = font.glyphs[static_cast<size_t>(index)];
            CHECK(glyph.advance > 0.0f);
            CHECK((letter == U' ' || glyph.size.x > 0.0f));
            width   += (previous >= 0 ? font.kern(previous, index) : 0.0f) + glyph.advance;
            previous = index;
        }
        CHECK_NEAR(measureText(font, name, font.pixelHeight, false), width, 1e-3f);
    }

    for (const char32_t dash : {U'\u2013', U'\u2014'}) {
        const FontGlyph& glyph = *font.glyph(dash);
        const glm::vec2  ink   = inkAcross(font, glyph);
        CHECK(ink.x > 0.0f);
        CHECK(ink.y < glyph.advance);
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

TEST("each character a font holds has one glyph, in the order of its ranges, and one between them has none") {
    for (uint32_t index = 0; index < FontAsset::GLYPH_COUNT; ++index) {
        CHECK(FontAsset::glyphIndex(FontAsset::codepointAt(index)) == static_cast<int>(index));
    }
    for (size_t i = 0; i + 1 < std::size(FontAsset::RANGES); ++i) {
        const char32_t between = FontAsset::RANGES[i].last + 1;
        if (between < FontAsset::RANGES[i + 1].first) CHECK(FontAsset::glyphIndex(between) == -1);
    }
    CHECK(FontAsset::glyphIndex(U'\u0400') == -1);
}

TEST("the capital of each character a font holds is drawn with glyphs the font holds too") {
    for (uint32_t index = 0; index < FontAsset::GLYPH_COUNT; ++index) {
        char32_t capital[2] = {};
        const int count     = Utf8::capitals(FontAsset::codepointAt(index), capital);
        for (int n = 0; n < count; ++n) CHECK(FontAsset::glyphIndex(capital[n]) >= 0);
    }
}
