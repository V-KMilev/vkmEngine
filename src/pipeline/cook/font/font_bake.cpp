#define VKM_LOG_CATEGORY "FONT"

#include "cook/font/font_bake.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "stb_rect_pack.h"
#include "stb_truetype.h"

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "io/asset/byte_stream.h"
#include "resource/asset/texture_asset.h"

namespace Vkm::Engine::Cook {

namespace {

constexpr unsigned char SDF_ONEDGE = 128;  ///< The value of the distance field on the edge of a glyph.

constexpr int   SMALLEST_LEVEL   = 1 << (FontAsset::MIP_LEVELS - 1);                                     ///< How many texels of the atlas one texel of its smallest mip level covers, on a side.
constexpr int   GUTTER           = SMALLEST_LEVEL;                                                       ///< The space between two glyphs, in texels, so that no texel of the smallest mip level mixes two glyphs.
constexpr int   MAX_ATLAS        = static_cast<int>(MAX_TEXTURE_EDGE / 2);                               ///< The longest side of an atlas, in texels.
constexpr int   SDF_PADDING      = std::max(GUTTER, static_cast<int>(FONT_BAKE_PIXELS * 0.09f + 0.5f));  ///< How far the distance field reaches around a glyph, in texels. Never less than the gutter, or the smallest mip level would make the strokes thinner.
constexpr float PIXEL_DIST_SCALE = static_cast<float>(SDF_ONEDGE) / static_cast<float>(SDF_PADDING);     ///< How much the field's value changes over one texel.
constexpr float FLATNESS         = 0.5f / PIXEL_DIST_SCALE;                                              ///< How far a curve's straight pieces may stray from it, in texels: half a step of the field's value.

constexpr size_t OFFSET_TABLE_BYTES = 12;  ///< The head of a font's list of tables, which holds their number at byte 4.
constexpr size_t TABLE_RECORD_BYTES = 16;  ///< One table in that list, which holds its offset at byte 8 and its length at byte 12.

// The flags of a component of a TrueType composite glyph, as the glyf table names them.
constexpr uint32_t ARG_1_AND_2_ARE_WORDS    = 0x0001;
constexpr uint32_t ARGS_ARE_XY_VALUES       = 0x0002;
constexpr uint32_t WE_HAVE_A_SCALE          = 0x0008;
constexpr uint32_t MORE_COMPONENTS          = 0x0020;
constexpr uint32_t WE_HAVE_AN_X_AND_Y_SCALE = 0x0040;
constexpr uint32_t WE_HAVE_A_TWO_BY_TWO     = 0x0080;
constexpr uint32_t SCALED_COMPONENT_OFFSET  = 0x0800;

constexpr size_t GLYPH_HEADER_BYTES = 10;  ///< A glyph's number of contours, then its box.

struct BakedGlyph {
    int                  glyph   = 0;  ///< 0 when the font does not have it.
    std::vector<uint8_t> field;        ///< The distance field, empty for a glyph without an outline.
    int                  width   = 0;
    int                  height  = 0;
    int                  xoff    = 0;
    int                  yoff    = 0;
    float                advance = 0.0f;
};

// One straight piece of a glyph's outline, in baked pixels with y down.
struct Edge {
    glm::vec2 from;
    glm::vec2 to;
};

// Takes a point of a glyph, in font units, to baked pixels.
struct Placement {
    glm::mat2 linear;
    glm::vec2 offset;

    glm::vec2 operator()(float x, float y) const { return linear * glm::vec2(x, y) + offset; }
};

// Each side a power of two, so that rows of one byte a texel stay aligned to four bytes. The width is the height or twice it, so that the atlas wastes at most half of itself.
glm::ivec2 packAtlas(std::vector<stbrp_rect>& rects) {
    // Tallest first, as stb_rect_pack orders what one call gives it. Its sort is the C library's, which orders glyphs of one size differently on each platform, so they are sorted here and given to it one by one.
    std::stable_sort(rects.begin(), rects.end(), [](const stbrp_rect& a, const stbrp_rect& b) {
        return a.h != b.h ? a.h > b.h : a.w > b.w;
    });

    int64_t area = 0;
    for (const stbrp_rect& r : rects) area += static_cast<int64_t>(r.w) * r.h;

    const auto grow = [](glm::ivec2& size) {
        if (size.x == size.y) size.x *= 2;
        else                  size.y *= 2;
    };
    glm::ivec2 size(SMALLEST_LEVEL);
    while (size.y < MAX_ATLAS && static_cast<int64_t>(size.x) * size.y < area) grow(size);

    for (;; grow(size)) {
        std::vector<stbrp_node> nodes(static_cast<size_t>(size.x));
        stbrp_context packer;
        stbrp_init_target(&packer, size.x, size.y, nodes.data(), size.x);
        bool fit = true;
        for (stbrp_rect& r : rects) {
            if (!stbrp_pack_rects(&packer, &r, 1)) fit = false;
        }
        if (fit || size.y >= MAX_ATLAS) return size;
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

int16_t int16At(const std::vector<uint8_t>& file, size_t at) {
    return static_cast<int16_t>(bigEndianAt(file, at, 2));
}

// A number of 2.14 bits, as a composite glyph's transform holds.
float f2Dot14At(const std::vector<uint8_t>& file, size_t at) {
    return static_cast<float>(int16At(file, at)) / 16384.0f;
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

// Where a TrueType glyph's outline starts in the file: none for a glyph without one, and for every glyph of a font of the CFF kind.
std::optional<size_t> glyfOffset(const stbtt_fontinfo& face, const std::vector<uint8_t>& ttf, int glyph) {
    if (face.cff.size > 0 || glyph >= face.numGlyphs) return std::nullopt;
    const bool shortForm = face.indexToLocFormat == 0;
    const size_t entry = shortForm ? 2 : 4;
    const size_t at    = static_cast<size_t>(face.loca) + entry * static_cast<size_t>(glyph);
    if (at + 2 * entry > ttf.size()) return std::nullopt;
    const size_t scale = shortForm ? 2 : 1;
    const size_t start = static_cast<size_t>(face.glyf) + scale * bigEndianAt(ttf, at, entry);
    const size_t end   = static_cast<size_t>(face.glyf) + scale * bigEndianAt(ttf, at + entry, entry);
    if (end > ttf.size() || end < start + GLYPH_HEADER_BYTES) return std::nullopt;
    return start;
}

// Uniform steps, as many as keep each step within FLATNESS of the curve: a step of 1/n strays at most (degree - 1) * degree / 8 of the control points' largest second difference, over n squared.
void appendCurve(std::vector<Edge>& out, const glm::vec2* points, int degree) {
    float bend = 0.0f;
    for (int i = 0; i + 2 <= degree; ++i) {
        bend = std::max(bend, glm::length(points[i] - 2.0f * points[i + 1] + points[i + 2]));
    }
    const float stray = static_cast<float>((degree - 1) * degree) / 8.0f * bend;
    const int   steps = std::max(1, static_cast<int>(std::ceil(std::sqrt(stray / FLATNESS))));

    glm::vec2 from = points[0];
    for (int step = 1; step <= steps; ++step) {
        const float t = static_cast<float>(step) / static_cast<float>(steps);
        glm::vec2   p[4];
        std::copy(points, points + degree + 1, p);
        for (int level = degree; level > 0; --level) {
            for (int i = 0; i < level; ++i) p[i] = glm::mix(p[i], p[i + 1], t);
        }
        out.push_back(Edge{from, p[0]});
        from = p[0];
    }
}

// How many numbers of 2.14 bits follow a component's offsets: one scale, a scale for each axis, or a 2x2 matrix.
size_t scaleCount(uint32_t flags) {
    if (flags & WE_HAVE_A_SCALE) return 1;
    if (flags & WE_HAVE_AN_X_AND_Y_SCALE) return 2;
    if (flags & WE_HAVE_A_TWO_BY_TWO) return 4;
    return 0;
}

// The matrix's columns are (xscale, scale01) and (scale10, yscale), as the glyf table orders them.
glm::mat2 componentLinear(const std::vector<uint8_t>& ttf, size_t at, size_t scales) {
    const auto number = [&](size_t i) { return f2Dot14At(ttf, at + 2 * i); };
    if (scales == 1) return glm::mat2(number(0));
    if (scales == 2) return glm::mat2(number(0), 0.0f, 0.0f, number(1));
    if (scales == 4) return glm::mat2(number(0), number(1), number(2), number(3));
    return glm::mat2(1.0f);
}

void appendComponents(
    const stbtt_fontinfo& face,
    const std::vector<uint8_t>& ttf,
    size_t at,
    const Placement& place,
    std::vector<int>& placing,
    std::vector<Edge>& out
);

// A glyph that is its own part is left out, so that a broken font cannot loop.
void appendOutline(
    const stbtt_fontinfo& face,
    const std::vector<uint8_t>& ttf,
    int glyph,
    const Placement& place,
    std::vector<int>& placing,
    std::vector<Edge>& out
) {
    if (std::find(placing.begin(), placing.end(), glyph) != placing.end()) return;
    const std::optional<size_t> at = glyfOffset(face, ttf, glyph);
    // stb_truetype would read where the loca table points all the same, and follow a composite there without end.
    if (!at && face.cff.size == 0) return;
    if (at && int16At(ttf, *at) < 0) {
        placing.push_back(glyph);
        appendComponents(face, ttf, *at + GLYPH_HEADER_BYTES, place, placing, out);
        placing.pop_back();
        return;
    }

    stbtt_vertex* vertices = nullptr;
    const int count = stbtt_GetGlyphShape(&face, glyph, &vertices);
    glm::vec2 pen(0.0f);
    for (int i = 0; i < count; ++i) {
        const stbtt_vertex& v = vertices[i];
        const glm::vec2 end   = place(v.x, v.y);
        if (v.type == STBTT_vline) {
            out.push_back(Edge{pen, end});
        } else if (v.type == STBTT_vcurve) {
            const glm::vec2 points[] = {pen, place(v.cx, v.cy), end};
            appendCurve(out, points, 2);
        } else if (v.type == STBTT_vcubic) {
            const glm::vec2 points[] = {pen, place(v.cx, v.cy), place(v.cx1, v.cy1), end};
            appendCurve(out, points, 3);
        }
        pen = end;
    }
    stbtt_FreeShape(&face, vertices);
}

// stb_truetype multiplies a scaled component by its scale twice (stbtt__GetGlyphShapeTT), so a composite's parts are placed here.
void appendComponents(
    const stbtt_fontinfo& face,
    const std::vector<uint8_t>& ttf,
    size_t at,
    const Placement& place,
    std::vector<int>& placing,
    std::vector<Edge>& out
) {
    for (uint32_t flags = MORE_COMPONENTS; (flags & MORE_COMPONENTS) && at + 4 <= ttf.size();) {
        flags = bigEndianAt(ttf, at, 2);
        const int component = static_cast<int>(bigEndianAt(ttf, at + 2, 2));
        at += 4;

        // Its two offsets, then the numbers of its transform.
        const size_t offsetBytes = (flags & ARG_1_AND_2_ARE_WORDS) ? 4 : 2;
        const size_t scales      = scaleCount(flags);
        if (at + offsetBytes + 2 * scales > ttf.size()) return;
        const auto arg = [&](size_t i) -> float {
            return offsetBytes == 4 ? int16At(ttf, at + 2 * i) : static_cast<int8_t>(ttf[at + i]);
        };
        glm::vec2 offset(arg(0), arg(1));
        at += offsetBytes;
        const glm::mat2 linear = componentLinear(ttf, at, scales);
        at += 2 * scales;

        // A component placed by matching its points to the glyph's is left out, as stb_truetype cannot place one either.
        if (!(flags & ARGS_ARE_XY_VALUES)) continue;
        if (flags & SCALED_COMPONENT_OFFSET) offset = linear * offset;
        appendOutline(face, ttf, component, {place.linear * linear, place(offset.x, offset.y)}, placing, out);
    }
}

// The squared distance from `p` to the nearest edge, or `most` squared when none is nearer.
float nearestSquared(const std::vector<Edge>& edges, glm::vec2 p, float most) {
    float nearest = most * most;
    for (const Edge& e : edges) {
        const glm::vec2 along = e.to - e.from;
        const float span = glm::dot(along, along);
        const float t    = span > 0.0f ? glm::dot(p - e.from, along) / span : 0.0f;
        const glm::vec2 gap = e.from + glm::clamp(t, 0.0f, 1.0f) * along - p;
        nearest = std::min(nearest, glm::dot(gap, gap));
    }
    return nearest;
}

// The field at the middle of each texel: the distance to the nearest edge, positive inside the outline by the nonzero rule. An edge further than the field reaches is skipped, as the value there is clamped.
void fillField(const std::vector<Edge>& edges, BakedGlyph& g) {
    glm::vec2 low(edges.front().from);
    glm::vec2 high(low);
    for (const Edge& e : edges) {
        low  = glm::min(low, glm::min(e.from, e.to));
        high = glm::max(high, glm::max(e.from, e.to));
    }
    g.xoff   = static_cast<int>(std::floor(low.x)) - SDF_PADDING;
    g.yoff   = static_cast<int>(std::floor(low.y)) - SDF_PADDING;
    g.width  = static_cast<int>(std::ceil(high.x)) + SDF_PADDING - g.xoff;
    g.height = static_cast<int>(std::ceil(high.y)) + SDF_PADDING - g.yoff;
    g.field.resize(static_cast<size_t>(g.width) * static_cast<size_t>(g.height));

    const float reach = static_cast<float>(SDF_PADDING);
    std::vector<Edge>                  close;
    std::vector<std::pair<float, int>> crossings;
    for (int row = 0; row < g.height; ++row) {
        const float y = static_cast<float>(g.yoff + row) + 0.5f;
        close.clear();
        crossings.clear();
        for (const Edge& e : edges) {
            const auto [top, bottom] = std::minmax(e.from.y, e.to.y);
            if (top - reach <= y && y <= bottom + reach) close.push_back(e);
            // Half open, so that a row through a corner crosses one of its two edges.
            if ((e.from.y <= y) == (e.to.y <= y)) continue;
            const float x = e.from.x + (y - e.from.y) / (e.to.y - e.from.y) * (e.to.x - e.from.x);
            crossings.emplace_back(x, e.to.y > e.from.y ? 1 : -1);
        }
        std::sort(crossings.begin(), crossings.end());

        uint8_t* line  = g.field.data() + static_cast<size_t>(row) * static_cast<size_t>(g.width);
        size_t crossed = 0;
        int winding    = 0;
        for (int column = 0; column < g.width; ++column) {
            const glm::vec2 p(static_cast<float>(g.xoff + column) + 0.5f, y);
            while (crossed < crossings.size() && crossings[crossed].first < p.x) {
                winding += crossings[crossed++].second;
            }
            const float distance = (winding != 0 ? 1.0f : -1.0f) * std::sqrt(nearestSquared(close, p, reach));
            const float value    = std::round(static_cast<float>(SDF_ONEDGE) + PIXEL_DIST_SCALE * distance);
            line[column] = static_cast<uint8_t>(std::clamp(value, 0.0f, 255.0f));
        }
    }
}

// Each glyph writes to its own place, and stb_truetype only reads the font.
std::vector<BakedGlyph> renderGlyphs(
    const stbtt_fontinfo& font,
    const std::vector<uint8_t>& ttf,
    float scale
) {
    const Placement toPixels{glm::mat2(scale, 0.0f, 0.0f, -scale), glm::vec2(0.0f)};
    std::vector<BakedGlyph> baked(FontAsset::GLYPH_COUNT);
    Platform::parallelFor(FontAsset::GLYPH_COUNT, 8, [&](size_t i) {
        BakedGlyph& g = baked[i];
        const char32_t codepoint = FontAsset::codepointAt(static_cast<uint32_t>(i));
        g.glyph = stbtt_FindGlyphIndex(&font, static_cast<int>(codepoint));
        if (g.glyph == 0) return;

        int advance = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&font, g.glyph, &advance, &lsb);
        g.advance = advance * scale;

        // A glyph without an outline, such as a space, still has its width.
        std::vector<Edge> edges;
        std::vector<int>  placing;
        appendOutline(font, ttf, g.glyph, toPixels, placing, edges);
        if (!edges.empty()) fillField(edges, g);
    });
    return baked;
}

// Each field already includes SDF_PADDING texels around the glyph.
glm::ivec2 packGlyphs(const std::vector<BakedGlyph>& baked, std::vector<stbrp_rect>& rects) {
    rects.clear();
    rects.reserve(baked.size());
    for (size_t i = 0; i < baked.size(); ++i) {
        if (baked[i].field.empty()) continue;
        stbrp_rect r{};
        r.id = static_cast<int>(i);
        r.w  = static_cast<stbrp_coord>(baked[i].width + GUTTER);
        r.h  = static_cast<stbrp_coord>(baked[i].height + GUTTER);
        rects.push_back(r);
    }
    return packAtlas(rects);
}

int fillAtlas(
    const std::vector<BakedGlyph>& baked,
    const std::vector<stbrp_rect>& rects,
    glm::ivec2 atlasSize,
    FontAsset& out
) {
    std::vector<const stbrp_rect*> rectForGlyph(baked.size(), nullptr);
    int unpacked = 0;
    for (const stbrp_rect& r : rects) {
        if (r.was_packed) rectForGlyph[static_cast<size_t>(r.id)] = &r;
        else              ++unpacked;
    }

    const size_t width = static_cast<size_t>(atlasSize.x);
    out.atlasPixels.assign(width * static_cast<size_t>(atlasSize.y), 0);
    out.atlasWidth  = static_cast<uint32_t>(atlasSize.x);
    out.atlasHeight = static_cast<uint32_t>(atlasSize.y);

    const glm::vec2 perTexel = 1.0f / glm::vec2(atlasSize);
    for (size_t i = 0; i < baked.size(); ++i) {
        const BakedGlyph& g = baked[i];
        const stbrp_rect* r = rectForGlyph[i];
        FontGlyph& glyph    = out.glyphs[i];
        glyph.advance = g.advance;
        if (!r) continue;

        for (int y = 0; y < g.height; ++y) {
            const auto from = g.field.begin() + static_cast<ptrdiff_t>(y) * g.width;
            const auto to   = out.atlasPixels.begin() + static_cast<ptrdiff_t>((r->y + y) * width + r->x);
            std::copy(from, from + g.width, to);
        }
        glyph.size   = {static_cast<float>(g.width), static_cast<float>(g.height)};
        glyph.offset = {static_cast<float>(g.xoff), static_cast<float>(g.yoff)};
        glyph.uvMin  = glm::vec2(r->x, r->y) * perTexel;
        glyph.uvMax  = glm::vec2(r->x + g.width, r->y + g.height) * perTexel;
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
    const std::vector<BakedGlyph> baked = renderGlyphs(face, ttf, scale);

    std::vector<stbrp_rect> rects;
    const glm::ivec2 atlasSize = packGlyphs(baked, rects);
    FontAsset font;
    const int unpacked = fillAtlas(baked, rects, atlasSize, font);
    if (unpacked > 0) {
        LOG_WARNING(
            "Font %s: %d glyph(s) did not fit a %dx%d atlas and will not render",
            file.string().c_str(),
            unpacked,
            atlasSize.x,
            atlasSize.y
        );
    }

    int ascent = 0, descent = 0, lineGap = 0;
    stbtt_GetFontVMetrics(&face, &ascent, &descent, &lineGap);
    out.pixelHeight = FONT_BAKE_PIXELS;
    out.ascent      = ascent * scale;
    out.descent     = descent * scale;
    out.lineHeight  = (ascent - descent + lineGap) * scale;
    out.atlasWidth  = font.atlasWidth;
    out.atlasHeight = font.atlasHeight;
    out.atlasPixels = std::move(font.atlasPixels);
    out.glyphs      = font.glyphs;
    out.kerning     = kerningOf(face, baked, scale);

    const auto has = [](const BakedGlyph& g) { return g.glyph != 0; };
    LOG_INFO(
        "Baked SDF font %s (%td of %u glyphs, %zu kerning pairs, %dx%d atlas at %dpx)",
        file.string().c_str(),
        std::count_if(baked.begin(), baked.end(), has),
        FontAsset::GLYPH_COUNT,
        out.kerning.size(),
        atlasSize.x,
        atlasSize.y,
        static_cast<int>(FONT_BAKE_PIXELS)
    );
    return true;
}

} // namespace Vkm::Engine::Cook
