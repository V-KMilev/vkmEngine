#define VKM_LOG_CATEGORY "UI"

#include "system/ui/ui_draw_writer.h"

#include <cmath>
#include <limits>

#include "vkm_log/logger.h"

#include "resource/resource_manager.h"
#include "resource/asset/font_asset.h"
#include "system/ui/text_layout.h"
#include "system/ui/ui_fonts.h"

namespace Vkm::Engine {

namespace {

// An exact comparison is right, because elements under one panel hold copies of the same clip.
bool sameClip(const UIRect& a, const UIRect& b) {
    return a.pos == b.pos && a.size == b.size;
}

glm::vec4 faded(glm::vec4 color, float opacity) {
    color.w *= opacity;
    return color;
}

void addRun(
    UIDrawData& out,
    uint32_t first,
    uint32_t count,
    FontHandle font,
    TextureHandle image,
    const UIRect& clip
) {
    if (!out.commands.empty()) {
        UIDrawCmd& last = out.commands.back();
        const bool sameAtlas = !font || !last.font || last.font == font;
        const bool sameImage = !image || !last.image || last.image == image;
        if (sameAtlas && sameImage && sameClip(last.clip, clip) && last.firstQuad + last.quadCount == first) {
            last.quadCount += count;
            if (font)  last.font  = font;
            if (image) last.image = image;
            return;
        }
    }
    out.commands.push_back(UIDrawCmd{first, count, clip, font, image});
}

} // namespace

glm::vec2 nothingDrawn() {
    return glm::vec2(std::numeric_limits<float>::lowest());
}

void UIDrawWriter::addShape(
    UIDrawData& out,
    const UIPlace& place,
    const glm::vec4& color,
    const UIShape& shape,
    TextureHandle image
) {
    const glm::vec4 top = faded(color, place.opacity);
    // A negative radius marks a glyph.
    const glm::vec2 edges = glm::vec2(glm::max(shape.cornerRadius, 0.0f), shape.borderWidth) * place.scale;
    const uint32_t  first = static_cast<uint32_t>(out.quads.size());
    out.quads.push_back(UIQuad{
        glm::vec4(place.rect.pos, place.rect.max()),
        glm::vec4(0.0f, 0.0f, 1.0f, 1.0f),
        top,
        shape.gradient ? faded(shape.bottomColor, place.opacity) : top,
        faded(shape.borderColor, place.opacity),
        glm::vec3(edges, image ? 1.0f : 0.0f)
    });
    addRun(out, first, 1, {}, image, place.clip);
}

glm::vec2 UIDrawWriter::addText(
    UIDrawData& out,
    const UIPlace& place,
    const UIText& text,
    const ResourceManager& resources
) {
    const FontHandle fontHandle = fontOf(text, resources);
    if (!fontHandle) return nothingDrawn();
    const FontAsset& font = resources.get(fontHandle);

    const float scale = text.pixelSize * place.scale / font.pixelHeight;
    breakLines(text, font, scale, place.rect.size.x);

    const float lineStep    = font.lineHeight * scale;
    const float blockHeight = linesHeight(font, scale);

    float firstBaseline = place.rect.pos.y + font.ascent * scale;
    if (text.valign == UIText::VAlign::Middle) {
        firstBaseline += (place.rect.size.y - blockHeight) * 0.5f;
    } else if (text.valign == UIText::VAlign::Bottom) {
        firstBaseline += place.rect.size.y - blockHeight;
    }

    const glm::vec4 face   = faded(text.color, place.opacity);
    const glm::vec4 shadow = faded(text.shadow, place.opacity);
    const glm::vec2 drop(text.pixelSize * place.scale * UIText::SHADOW_DROP);
    const uint32_t first = static_cast<uint32_t>(out.quads.size());

    // Lines and baselines are at whole pixels, so that small text is sharp.
    glm::vec2 drawnTo  = nothingDrawn();
    float     baseline = firstBaseline;
    for (size_t index = 0; index < m_lines.size(); ++index) {
        baseline = std::round(firstBaseline + static_cast<float>(index) * lineStep);
        const glm::vec2 origin(placeLine(m_lines[index], font, scale, place.rect, text), baseline);

        // The whole line's shadow comes first, so that it covers no letter.
        if (text.shadow.w > 0.0f) drawnTo = glm::max(drawnTo, addGlyphs(out, origin, drop, scale, shadow));
        drawnTo = glm::max(drawnTo, addGlyphs(out, origin, glm::vec2(0.0f), scale, face));
    }

    const uint32_t count = static_cast<uint32_t>(out.quads.size()) - first;
    if (count == 0) return nothingDrawn();
    addRun(out, first, count, fontHandle, {}, place.clip);

    // The text ends at the descent of the last line and not at the lowest pixel drawn.
    drawnTo.y = glm::max(drawnTo.y, baseline - font.descent * scale);
    return drawnTo;
}

float UIDrawWriter::measure(
    const UIText& text,
    int axis,
    float scale,
    float width,
    const ResourceManager& resources
) {
    const FontHandle fontHandle = fontOf(text, resources);
    if (!fontHandle) return 0.0f;
    const FontAsset& font = resources.get(fontHandle);

    const float pixelSize = text.pixelSize * scale;
    breakLines(text, font, pixelSize / font.pixelHeight, width);
    if (axis == 1) return linesHeight(font, pixelSize / font.pixelHeight);
    float longest = 0.0f;
    for (const std::string_view line : m_lines) {
        longest = glm::max(longest, measureText(font, line, pixelSize, text.capitals));
    }
    return longest;
}

FontHandle UIDrawWriter::fontOf(const UIText& text, const ResourceManager& resources) {
    if (text.text.empty()) return {};
    const FontHandle font = uiFont(resources, text.font);
    // An empty name is the engine's font, which loadFonts reports.
    if (!font && !text.font.empty() && m_missingFonts.insert(text.font).second) {
        LOG_WARNING(
            "The font '%s' is not loaded, so its text draws nothing; project.json's fonts list the game's",
            text.font.c_str()
        );
    }
    return font && resources.get(font).pixelHeight > 0.0f ? font : FontHandle{};
}

float UIDrawWriter::linesHeight(const FontAsset& font, float scale) const {
    // The descent is a negative number.
    const float fontHeight = (font.ascent - font.descent) * scale;
    return fontHeight + static_cast<float>(m_lines.size() - 1) * (font.lineHeight * scale);
}

void UIDrawWriter::breakLines(const UIText& text, const FontAsset& font, float scale, float maxWidth) {
    m_lines.clear();
    const std::string_view words = text.text;
    size_t start = 0;
    while (true) {
        size_t end = words.find('\n', start);
        if (end == std::string_view::npos) end = words.size();

        // An empty line is also a line.
        const std::string_view line = words.substr(start, end - start);
        if (text.wrap && !line.empty()) {
            wrapLine(line, font, scale, maxWidth, text.capitals);
        } else {
            m_lines.push_back(line);
        }

        if (end == words.size()) return;
        start = end + 1;
    }
}

void UIDrawWriter::wrapLine(
    std::string_view line,
    const FontAsset& font,
    float scale,
    float maxWidth,
    bool capitals
) {
    size_t cursor = 0;
    while (cursor < line.size()) {
        const std::string_view rest = line.substr(cursor);
        size_t overflow  = std::string_view::npos;
        size_t lastSpace = std::string_view::npos;
        // A space never makes a line too long. It may go past the edge, and the break removes it.
        walkGlyphs(font, rest, scale, capitals, [&](size_t at, const FontGlyph& glyph, float pen) {
            if (rest[at] == ' ') {
                lastSpace = at;
                return true;
            }
            if (at > 0 && pen + glyph.advance * scale > maxWidth) {
                overflow = at;
                return false;
            }
            return true;
        });
        if (overflow == std::string_view::npos) {
            m_lines.push_back(rest);
            return;
        }
        const bool   atSpace = lastSpace != std::string_view::npos;
        const size_t breakAt = atSpace ? lastSpace : overflow;
        m_lines.push_back(rest.substr(0, breakAt));
        // A break inside a word has no space to go past.
        cursor += atSpace ? breakAt + 1 : breakAt;
    }
}

float UIDrawWriter::placeLine(
    std::string_view line,
    const FontAsset& font,
    float scale,
    const UIRect& rect,
    const UIText& text
) {
    m_placed.clear();
    const auto keep = [&](size_t, const FontGlyph& glyph, float pen) {
        if (glyph.size.x > 0.0f && glyph.size.y > 0.0f) m_placed.push_back({&glyph, pen});
        return true;
    };
    const float width = walkGlyphs(font, line, scale, text.capitals, keep);

    float x = rect.pos.x;
    if (text.align == UIText::Align::Center)     x += (rect.size.x - width) * 0.5f;
    else if (text.align == UIText::Align::Right) x += rect.size.x - width;
    return std::round(x);
}

glm::vec2 UIDrawWriter::addGlyphs(
    UIDrawData& out,
    const glm::vec2& origin,
    const glm::vec2& offset,
    float scale,
    const glm::vec4& color
) const {
    glm::vec2 drawnTo = nothingDrawn();
    for (const PlacedGlyph& placed : m_placed) {
        const FontGlyph& glyph = *placed.glyph;
        const glm::vec2 p0 = offset + glm::vec2{
            origin.x + placed.pen + glyph.offset.x * scale,
            origin.y + glyph.offset.y * scale
        };
        const glm::vec2 p1 = p0 + glyph.size * scale;
        out.quads.push_back(UIQuad{
            glm::vec4(p0, p1),
            glm::vec4(glyph.uvMin, glyph.uvMax),
            color,
            color,
            glm::vec4(0.0f),
            glm::vec3(UI_TEXT_MARK, 0.0f, 0.0f)
        });
        drawnTo = glm::max(drawnTo, p1);
    }
    return drawnTo;
}

} // namespace Vkm::Engine
