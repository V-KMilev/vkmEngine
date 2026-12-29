#include "system/ui/ui_text_fields.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/event/event_bus.h"
#include "base/utf8.h"
#include "core/clock.h"
#include "core/frame_context.h"
#include "core/input_map.h"
#include "core/frame/ui_events.h"
#include "ecs/scene.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_text_field.h"
#include "resource/resource_manager.h"
#include "system/ui/text_layout.h"
#include "system/ui/ui_draw_writer.h"
#include "system/ui/ui_fonts.h"

namespace Vkm::Engine {

namespace {

using Platform::Key;

const FontAsset* fontOf(const ResourceManager& resources, const UIText& text) {
    const FontHandle handle = uiFont(resources, text.font);
    if (!handle) return nullptr;
    const FontAsset& font = resources.get(handle);
    return font.pixelHeight > 0.0f ? &font : nullptr;
}

// In reference pixels from the field's left, as UIDrawWriter places the line. One wider than the field starts at @p scrolled.
float lineStart(const FontAsset& font, const UIText& text, float width, float scrolled) {
    const float line = measureText(font, text.text, text.pixelSize, text.capitals);
    if (line > width) return scrolled;
    if (text.align == UIText::Align::Center) return (width - line) * 0.5f;
    if (text.align == UIText::Align::Right)  return width - line;
    return 0.0f;
}

// By the middle of each written character, which in capitals may be two glyphs.
size_t boundaryNear(const FontAsset& font, const UIText& text, float x) {
    const float scale = text.pixelSize / font.pixelHeight;
    size_t held = std::string::npos;
    float left  = 0.0f;
    float right = 0.0f;
    const auto past = [&] { return held == std::string::npos || x >= (left + right) * 0.5f; };
    walkGlyphs(font, text.text, scale, text.capitals, [&](size_t start, const FontGlyph& glyph, float pen) {
        if (start != held) {
            if (!past()) return false;
            held = start;
            left = pen;
        }
        right = pen + glyph.advance * scale;
        return true;
    });
    return past() ? text.text.size() : held;
}

bool isFull(std::string_view typed, uint32_t maxLength) {
    size_t characters = 0;
    for (size_t at = 0; at < typed.size(); ++characters) Utf8::next(typed, at);
    return maxLength > 0 && characters >= maxLength;
}

void edit(const InputMap& input, uint32_t maxLength, std::string& typed, size_t& at) {
    for (const char32_t c : input.text()) {
        if (isFull(typed, maxLength)) break;
        std::string character;
        Utf8::append(character, c);
        typed.insert(at, character);
        at += character.size();
    }
    if (input.typed(Key::Backspace) && at > 0) {
        const size_t from = Utf8::previous(typed, at);
        typed.erase(from, at - from);
        at = from;
    }
    if (input.typed(Key::Delete) && at < typed.size()) {
        size_t to = at;
        Utf8::next(typed, to);
        typed.erase(at, to - at);
    }
    if (input.typed(Key::Left) && at > 0) at = Utf8::previous(typed, at);
    if (input.typed(Key::Right) && at < typed.size()) Utf8::next(typed, at);
    if (input.typed(Key::Home)) at = 0;
    if (input.typed(Key::End)) at = typed.size();
}

} // namespace

void TextFields::click(FrameContext& ctx, EntityId field, float pointerX, float width) {
    focusField(ctx.scene, field);
    // What is typed in the frame of the click goes into the field too.
    ctx.input.setTextFocused(true);
    TextFocus& focus = ctx.scene.state<TextFocus>();
    focus.caretTime = 0.0f;

    const UIText* text    = ctx.scene.tryGet<UIText>(field);
    const FontAsset* font = text ? fontOf(ctx.resources, *text) : nullptr;
    if (font) focus.caretAt = boundaryNear(*font, *text, pointerX - lineStart(*font, *text, width, focus.lineStart));
}

void TextFields::type(FrameContext& ctx) {
    const InputMap& input = ctx.input;
    TextFocus& focus = ctx.scene.state<TextFocus>();
    const UITextField* field = ctx.scene.tryGet<UITextField>(focus.field);
    UIText* text = ctx.scene.tryGet<UIText>(focus.field);
    // Given the focus in this frame, it has the keys from the next.
    if (!field || !text || !input.textFocused()) return;
    focus.caretTime += ctx.clock.deltaTime();
    // The game may have written a shorter text, or one that the old place cuts in two.
    focus.caretAt = Utf8::fittingPrefix(text->text, focus.caretAt);

    const size_t was    = focus.caretAt;
    const size_t length = text->text.size();
    edit(input, field->maxLength, text->text, focus.caretAt);
    if (focus.caretAt != was || text->text.size() != length) focus.caretTime = 0.0f;
    if (input.typed(Key::Enter) || input.typed(Key::KeypadEnter)) {
        ctx.events.enqueue(UISubmitEvent{focus.field, text->text});
    }
    if (input.typed(Key::Escape)) focusField(ctx.scene, {});
}

void TextFields::showCaret(Scene& scene, EntityId entity) {
    const UITextField* field = scene.tryGet<UITextField>(entity);
    UIElement* caret = field ? scene.tryGet<UIElement>(field->caret) : nullptr;
    if (!caret) return;
    const TextFocus& focus = scene.state<TextFocus>();
    const bool lit = std::fmod(focus.caretTime, 2.0f * CARET_BLINK) < CARET_BLINK;
    caret->opacity = focus.field == entity && lit ? 1.0f : 0.0f;
}

UIPlace TextFields::placeLine(FrameContext& ctx, EntityId entity, const UIPlace& place) {
    Scene& scene = ctx.scene;
    const UITextField* field = scene.tryGet<UITextField>(entity);
    if (!field) return place;
    TextFocus& focus   = scene.state<TextFocus>();
    const bool focused = focus.field == entity;
    UIElement* caret   = scene.tryGet<UIElement>(field->caret);

    const UIText* text    = scene.tryGet<UIText>(entity);
    const FontAsset* font = text ? fontOf(ctx.resources, *text) : nullptr;
    if (!font) return place;
    const float width = place.rect.size.x / place.scale;
    const float line  = measureText(*font, text->text, text->pixelSize, text->capitals);
    const std::string_view before(text->text.data(), focused ? Utf8::fittingPrefix(text->text, focus.caretAt) : 0);
    const float typed = measureText(*font, before, text->pixelSize, text->capitals);
    if (focused && line > width) {
        // Moved no further than the caret needs, and never off an end of the line.
        const float inSight = glm::clamp(focus.lineStart, -typed, width - typed);
        focus.lineStart = glm::clamp(inSight, width - line, 0.0f);
    } else if (focused) {
        focus.lineStart = 0.0f;
    }
    const float start = lineStart(*font, *text, width, focused ? focus.lineStart : 0.0f);
    if (caret && focused) {
        caret->anchor.x   = 0.0f;
        caret->position.x = start + typed;
    }
    if (line <= width) return place;

    UIPlace cut = place;
    cut.clip = place.clip.intersected({{place.rect.pos.x, place.clip.pos.y}, {place.rect.size.x, place.clip.size.y}});
    cut.rect.pos.x += start * place.scale;
    cut.rect.size.x = line * place.scale;
    return cut;
}

void TextFields::settle(FrameContext& ctx) {
    Scene& scene = ctx.scene;
    const EntityId field = scene.state<TextFocus>().field;
    if (!scene.has<UITextField>(field) || isHidden(scene, field)) focusField(scene, {});
    ctx.input.setTextFocused(static_cast<bool>(scene.state<TextFocus>().field));
}

} // namespace Vkm::Engine
