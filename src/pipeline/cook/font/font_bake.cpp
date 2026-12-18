#define VKM_LOG_CATEGORY "FONT"

#include "cook/font/font_bake.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <utility>
#include <vector>

#include "stb_rect_pack.h"
#include "stb_truetype.h"

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "io/asset/byte_stream.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine::Cook {

namespace {

constexpr unsigned char SDF_ONEDGE = 128;  ///< The value of the distance field on the edge of a glyph.

constexpr int GUTTER      = 1 << (FontAsset::MIP_LEVELS - 1);                                     ///< The space between two glyphs, in texels: as many as the smallest mip level joins into one, so that no texel mixes two glyphs.
constexpr int MAX_ATLAS   = static_cast<int>(MAX_TEXTURE_EDGE / 2);                               ///< The largest side of an atlas, in texels.
constexpr int SDF_PADDING = std::max(GUTTER, static_cast<int>(FONT_BAKE_PIXELS * 0.09f + 0.5f));  ///< How far the distance field reaches around a glyph, in texels. Never less than the gutter, or the smallest mip level would make the strokes thinner.

constexpr size_t OFFSET_TABLE_BYTES = 12;  ///< The head of a font's list of tables, which holds their number at byte 4.
constexpr size_t TABLE_RECORD_BYTES = 16;  ///< One table in that list, which holds its offset at byte 8 and its length at byte 12.

struct BakedGlyph {
    int            glyph   = 0;        ///< 0 when the font does not have it.
    unsigned char* bits    = nullptr;  ///< The distance field, allocated by stb.
    int            width   = 0;
    int            height  = 0;
    int            xoff    = 0;
    int            yoff    = 0;
    float          advance = 0.0f;
};

// A power of two, so that rows with one byte for each texel stay aligned to four bytes.
int packAtlas(std::vector<stbrp_rect>& rects) {
    int64_t area = 0;
    for (const stbrp_rect& r : rects) area += static_cast<int64_t>(r.w) * r.h;

    int size = 256;
    while (size < MAX_ATLAS && static_cast<int64_t>(size) * size < area) size *= 2;

    for (;; size *= 2) {
        std::vector<stbrp_node> nodes(static_cast<size_t>(size));
        stbrp_context packer;
        stbrp_init_target(&packer, size, size, nodes.data(), size);
        if (stbrp_pack_rects(&packer, rects.data(), static_cast<int>(rects.size())) || size >= MAX_ATLAS) {
            return size;
        }
    }
}

std::vector<uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<uint8_t> data;
    if (!file || !readRest(file, data)) return {};
    return data;
}

uint32_t bigEndianAt(const std::vector<uint8_t>& file, size_t at, size_t bytes) {
    uint32_t value = 0;
    for (size_t i = 0; i < bytes; ++i) value = (value << 8) | file[at + i];
    return value;
}

// stb_truetype takes no length, so it would read past the end of a file that is cut short.
bool tablesFit(const std::vector<uint8_t>& ttf, size_t face) {
    if (face > ttf.size() || ttf.size() - face < OFFSET_TABLE_BYTES) return false;
    const size_t first = face + OFFSET_TABLE_BYTES;
    const size_t end   = first + TABLE_RECORD_BYTES * bigEndianAt(ttf, face + 4, 2);
    if (end > ttf.size()) return false;
    for (size_t record = first; record < end; record += TABLE_RECORD_BYTES) {
        const uint64_t start  = bigEndianAt(ttf, record + 8, 4);
        const uint64_t length = bigEndianAt(ttf, record + 12, 4);
        if (start + length > ttf.size()) return false;
    }
    return true;
}

std::string openFace(const std::vector<uint8_t>& ttf, stbtt_fontinfo& font) {
    // stbtt_GetFontOffsetForIndex reads this much: a collection's head, which ends in the offset of its first font.
    constexpr size_t HEAD_BYTES = 16;
    if (ttf.size() < HEAD_BYTES) {
        return "is " + std::to_string(ttf.size()) + " bytes, too short to be a font file";
    }

    // It returns -1 for a file that is not a font, which stbtt_InitFont would take as an offset.
    const int offset = stbtt_GetFontOffsetForIndex(ttf.data(), 0);
    if (offset < 0) return "is not a font file";
    if (!tablesFit(ttf, static_cast<size_t>(offset))) {
        return "is cut short: its tables run past its " + std::to_string(ttf.size()) + " bytes";
    }

    if (!stbtt_InitFont(&font, ttf.data(), offset)) return "failed to parse";
    return {};
}

// Each glyph writes to its own place, and stb_truetype only reads the font.
std::vector<BakedGlyph> renderGlyphs(const stbtt_fontinfo& font, float scale) {
    const float pixelDistScale = static_cast<float>(SDF_ONEDGE) / static_cast<float>(SDF_PADDING);

    std::vector<BakedGlyph> baked(FontAsset::GLYPH_COUNT);
    Platform::parallelFor(FontAsset::GLYPH_COUNT, 8, [&](size_t i) {
        BakedGlyph& g = baked[i];
        const char32_t codepoint = FontAsset::codepointAt(static_cast<uint32_t>(i));
        g.glyph = stbtt_FindGlyphIndex(&font, static_cast<int>(codepoint));
        if (g.glyph == 0) return;

        int advance = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&font, g.glyph, &advance, &lsb);
        g.advance = advance * scale;
        // Null for a glyph without an outline, such as a space, which still has its width.
        g.bits = stbtt_GetGlyphSDF(
            &font,
            scale,
            g.glyph,
            SDF_PADDING,
            SDF_ONEDGE,
            pixelDistScale,
            &g.width,
            &g.height,
            &g.xoff,
            &g.yoff
        );
    });
    return baked;
}

// Each bitmap already includes SDF_PADDING texels of the field around the glyph.
int packGlyphs(const std::vector<BakedGlyph>& baked, std::vector<stbrp_rect>& rects) {
    rects.clear();
    rects.reserve(baked.size());
    for (size_t i = 0; i < baked.size(); ++i) {
        if (!baked[i].bits) continue;
        stbrp_rect r{};
        r.id = static_cast<int>(i);
        r.w  = static_cast<stbrp_coord>(baked[i].width + GUTTER);
        r.h  = static_cast<stbrp_coord>(baked[i].height + GUTTER);
        rects.push_back(r);
    }
    return packAtlas(rects);
}

int fillAtlas(
    std::vector<BakedGlyph>& baked,
    const std::vector<stbrp_rect>& rects,
    int atlasSize,
    FontAsset& out
) {
    std::vector<const stbrp_rect*> rectForGlyph(baked.size(), nullptr);
    int unpacked = 0;
    for (const stbrp_rect& r : rects) {
        if (r.was_packed) rectForGlyph[static_cast<size_t>(r.id)] = &r;
        else              ++unpacked;
    }

    out.atlasPixels.assign(static_cast<size_t>(atlasSize) * atlasSize, 0);
    out.atlasSize = static_cast<uint32_t>(atlasSize);

    const float invAtlas = 1.0f / static_cast<float>(atlasSize);
    for (size_t i = 0; i < baked.size(); ++i) {
        BakedGlyph& g = baked[i];
        const stbrp_rect* r = rectForGlyph[i];
        FontGlyph& glyph = out.glyphs[i];
        glyph.advance = g.advance;

        if (g.bits && r) {
            for (int y = 0; y < g.height; ++y) {
                for (int x = 0; x < g.width; ++x) {
                    out.atlasPixels[(r->y + y) * atlasSize + (r->x + x)] = g.bits[y * g.width + x];
                }
            }
            glyph.size   = {static_cast<float>(g.width), static_cast<float>(g.height)};
            glyph.offset = {static_cast<float>(g.xoff), static_cast<float>(g.yoff)};
            glyph.uvMin  = {r->x * invAtlas, r->y * invAtlas};
            glyph.uvMax  = {(r->x + g.width) * invAtlas, (r->y + g.height) * invAtlas};
        }
        if (g.bits) stbtt_FreeSDF(g.bits, nullptr);
    }
    return unpacked;
}

std::vector<KerningPair> kerningOf(
    const stbtt_fontinfo& font,
    const std::vector<BakedGlyph>& baked,
    float scale
) {
    std::vector<KerningPair> pairs;
    // The left glyph is in the outer loop, so the table is sorted by its key.
    for (uint32_t left = 0; left < FontAsset::GLYPH_COUNT; ++left) {
        if (baked[left].glyph == 0) continue;
        for (uint32_t right = 0; right < FontAsset::GLYPH_COUNT; ++right) {
            if (baked[right].glyph == 0) continue;
            const int adjust = stbtt_GetGlyphKernAdvance(&font, baked[left].glyph, baked[right].glyph);
            if (adjust == 0) continue;
            pairs.push_back(KerningPair{left * FontAsset::GLYPH_COUNT + right, adjust * scale});
        }
    }
    return pairs;
}

} // namespace

bool bakeFont(const std::filesystem::path& file, FontAsset& out, std::string& why) {
    const std::vector<uint8_t> ttf = readFile(file);
    stbtt_fontinfo face;
    why = ttf.empty() ? "could not be read" : openFace(ttf, face);
    if (!why.empty()) return false;

    const float scale = stbtt_ScaleForPixelHeight(&face, FONT_BAKE_PIXELS);
    std::vector<BakedGlyph> baked = renderGlyphs(face, scale);

    std::vector<stbrp_rect> rects;
    const int atlasSize = packGlyphs(baked, rects);
    FontAsset font;
    const int unpacked = fillAtlas(baked, rects, atlasSize, font);
    if (unpacked > 0) {
        LOG_WARNING(
            "Font %s: %d glyph(s) did not fit a %dx%d atlas and will not render",
            file.string().c_str(),
            unpacked,
            atlasSize,
            atlasSize
        );
    }

    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&face, &ascent, &descent, &lineGap);
    out.pixelHeight = FONT_BAKE_PIXELS;
    out.ascent      = ascent * scale;
    out.descent     = descent * scale;
    out.lineHeight  = (ascent - descent + lineGap) * scale;
    out.atlasSize   = font.atlasSize;
    out.atlasPixels = std::move(font.atlasPixels);
    out.glyphs      = font.glyphs;
    out.kerning     = kerningOf(face, baked, scale);
    LOG_INFO(
        "Baked SDF font %s (%u glyphs, %zu kerning pairs, %dx%d atlas at %dpx)",
        file.string().c_str(),
        FontAsset::GLYPH_COUNT,
        out.kerning.size(),
        atlasSize,
        atlasSize,
        static_cast<int>(FONT_BAKE_PIXELS)
    );
    return true;
}

} // namespace Vkm::Engine::Cook
