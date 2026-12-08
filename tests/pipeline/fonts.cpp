// The UI's fonts, as the cook bakes them.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "cook/cook.h"
#include "cook/font/font_bake.h"
#include "io/asset/asset_folder.h"
#include "io/asset/asset_names.h"
#include "io/asset/cooked/asset_cook.h"
#include "resource/asset/font_asset.h"
#include "system/ui/text_layout.h"

#include "harness/check.h"
#include "harness/cooking.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
namespace fs = std::filesystem;

TEST("a font file bakes at one height, every glyph in a place of its own, and measures text with the face's kerning") {
    FontAsset   font;
    std::string why;
    REQUIRE(Cook::bakeFont(engineFont(), font, why));
    CHECK(why.empty());
    CHECK(font.pixelHeight == Cook::FONT_BAKE_PIXELS);
    REQUIRE(font.atlasSize > 0);
    CHECK(font.atlasPixels.size() == static_cast<size_t>(font.atlasSize) * font.atlasSize);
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
        const float side = static_cast<float>(font.atlasSize);
        const auto  texel = [&](float uv) { return static_cast<int>(uv * side + 0.5f); };
        cells.push_back(
            {texel(glyph->uvMin.x), texel(glyph->uvMin.y), texel(glyph->uvMax.x), texel(glyph->uvMax.y)}
        );
        // The middle of an 'l' is ink, and a corner of its cell is not.
        if (c == 'l') {
            const Cell& cell = cells.back();
            const auto at = [&](int x, int y) {
                return font.atlasPixels[static_cast<size_t>(y) * font.atlasSize + static_cast<size_t>(x)];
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
    const float twoAV = measureText(font, "AV", 2.0f * baked);
    CHECK_NEAR(measureText(font, "AV", baked), apart + font.kern(a, v), 1e-3f);
    CHECK_NEAR(twoAV, 2.0f * measureText(font, "AV", baked), 1e-3f);
    CHECK(measureText(font, "", baked) == 0.0f);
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
    CHECK(cooked.atlasSize == baked.atlasSize);
    CHECK(cooked.atlasPixels == baked.atlasPixels);
    CHECK(std::memcmp(cooked.glyphs.data(), baked.glyphs.data(), sizeof(baked.glyphs)) == 0);
    REQUIRE(cooked.kerning.size() == baked.kerning.size());
    for (size_t i = 0; i < baked.kerning.size(); ++i) {
        CHECK(cooked.kerning[i].pair == baked.kerning[i].pair);
        CHECK(cooked.kerning[i].adjust == baked.kerning[i].adjust);
    }
}
