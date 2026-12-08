#pragma once

// A game's screen as the UI sees it.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "base/event/event_bus.h"
#include "core/clock.h"
#include "core/frame/ui_draw_data.h"
#include "core/frame/ui_events.h"
#include "core/host_chrome.h"
#include "core/input_map.h"
#include "ecs/scene.h"
#include "ecs/ui_build.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/hierarchy_operations.h"
#include "io/asset/asset_loader.h"
#include "io/asset/engine_assets.h"
#include "resource/resource_manager.h"
#include "vkm_platform/input/input_state.h"
#include "resource/asset/font_asset.h"
#include "system/hierarchy/hierarchy_system.h"
#include "system/ui/stats_window.h"
#include "system/ui/ui_system.h"

#include "harness/world.h"

namespace Vkm::Test {

inline constexpr const char* FONT = "test:font";  ///< The font every UI test draws with.

/**
 * @brief Add a font with known metrics under @p name.
 *
 * Baked 10 pixels high, with an ascent of 8, a descent of -2 and lines 12 apart. A glyph's ink is 8 by 10 and its advance 10, and an "A" before a "V" is kerned 3 closer.
 */
inline void addFont(Engine::ResourceManager& resources, const char* name = FONT) {
    Engine::FontAsset font;
    font.pixelHeight = 10.0f;
    font.ascent      = 8.0f;
    font.descent     = -2.0f;
    font.lineHeight  = 12.0f;
    for (Engine::FontGlyph& glyph : font.glyphs) {
        glyph.size    = {8.0f, 10.0f};
        glyph.offset  = {1.0f, -8.0f};
        glyph.advance = 10.0f;
        glyph.uvMax   = {0.1f, 0.1f};
    }
    font.glyphs[static_cast<size_t>(Engine::FontAsset::glyphIndex(U' '))].size = glm::vec2(0.0f);
    const auto first  = static_cast<uint32_t>(Engine::FontAsset::glyphIndex(U'A'));
    const auto second = static_cast<uint32_t>(Engine::FontAsset::glyphIndex(U'V'));
    const auto pair   = first * Engine::FontAsset::GLYPH_COUNT + second;
    font.kerning.push_back({pair, -3.0f});
    resources.add(std::move(font), name);
}

/// Return how many of @p draw's quads are glyphs.
inline size_t glyphsIn(const Engine::UIDrawData& draw) {
    const auto glyph = [](const Engine::UIQuad& q) { return q.style.x == Engine::UI_TEXT_MARK; };
    return static_cast<size_t>(std::count_if(draw.quads.begin(), draw.quads.end(), glyph));
}

/// Return whether @p draw holds a quad filled with @p color.
inline bool holdsColor(const Engine::UIDrawData& draw, const glm::vec4& color) {
    return std::any_of(
        draw.quads.begin(),
        draw.quads.end(),
        [&](const Engine::UIQuad& q) { return q.top == color; }
    );
}

/// Add the same font as the engine's own, which a text that names no font draws in.
inline void addEngineFont(Engine::ResourceManager& resources) {
    addFont(resources, Engine::engineAssetName(Engine::ENGINE_UI_FONT).c_str());
}

/**
 * @brief The UI of one screen, run frame by frame, under a mouse that the test moves.
 *
 * A canvas with the reference height of 1080 draws a reference pixel as a screen pixel.
 */
struct Screen {
    World                   frame;
    Engine::HierarchySystem hierarchy;
    Engine::UISystem        ui;
    Platform::InputState    mouse;

    std::vector<Engine::UIClickEvent> clicks;  ///< Every click that fired, in order.
    std::vector<Engine::UIValueEvent> values;  ///< Every value a control changed to, in order.

    explicit Screen(uint32_t width = 1920, uint32_t height = 1080) {
        frame.chrome.viewport = {0, 0, width, height};
        addFont(frame.resources);
        frame.events.subscribe<Engine::UIClickEvent>([this](const Engine::UIClickEvent& e) {
            clicks.push_back(e);
        });
        frame.events.subscribe<Engine::UIValueEvent>([this](const Engine::UIValueEvent& e) {
            values.push_back(e);
        });
    }

    Engine::Scene& scene() { return frame.scene; }

    /// Run one frame, from reading the mouse to delivering the events.
    const Engine::UIDrawData& show() {
        frame.input.update(mouse, frame.chrome.capturePointer, frame.chrome.captureKeyboard);
        hierarchy.update(frame);
        ui.update(frame);
        frame.events.flush();
        mouse.endFrame();
        return *frame.ui;
    }

    /// Run frames of one fixed step each, the clock paused, until a whole second of them has passed, as the stats count a second (StatsWindow).
    void showASecond() {
        Engine::Clock& clock = frame.clock;
        clock.setPaused(true);
        const int steps = static_cast<int>(std::ceil(Engine::StatsWindow::SECONDS / clock.fixedStep()));
        // One more, as a clock's first frame lasts no time.
        for (int i = 0; i <= steps; ++i) {
            clock.requestStep(1);
            clock.beginFrame();
            while (clock.consumeFixedStep()) {}
            show();
        }
    }

    void pointAt(const glm::vec2& at) { mouse.moveTo(at.x, at.y); }
    void press() { mouse.setButton(Platform::MouseButton::Left, true); }
    void release() { mouse.setButton(Platform::MouseButton::Left, false); }
    void turnWheel(float notches) { mouse.addScroll(notches); }

    /// Press and let go at @p at, one frame each.
    void click(const glm::vec2& at) {
        pointAt(at);
        press();
        show();
        release();
        show();
    }

    /// Return where @p entity was laid out last frame, in screen pixels.
    Engine::UIRect rectOf(Engine::EntityId entity) {
        return frame.scene.get<Engine::UIElement>(entity).screenRect;
    }
    glm::vec2 middleOf(Engine::EntityId entity) { return rectOf(entity).pos + rectOf(entity).size * 0.5f; }

    /// Add a plain rectangle of @p color at @p at under @p parent.
    Engine::EntityId image(
        Engine::EntityId parent,
        const Engine::UIElement& at,
        const glm::vec4& color = glm::vec4(1.0f)
    ) {
        return Engine::UI::panel(frame.scene, parent, at, color);
    }

    /// Add a box that draws nothing at @p at under @p parent.
    Engine::EntityId box(Engine::EntityId parent, const Engine::UIElement& at) {
        const Engine::EntityId id = frame.scene.createEntity();
        frame.scene.add(id, at);
        Engine::HierarchyOperations::setParent(frame.scene, id, parent);
        return id;
    }
};

/// Return an element of @p size whose top left corner is @p at from its parent's.
inline Engine::UIElement topLeft(
    const glm::vec2& at,
    const glm::vec2& size
) { return Engine::UIElement::at({0.0f, 0.0f}, at, size); }

} // namespace Vkm::Test
