// Where each element lands, what each quad carries and the order they are drawn in.

#include <string>
#include <utility>
#include <vector>

#include "core/frame/arrival/scene_change.h"
#include "debug/draw/debug_draw.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_text.h"
#include "resource/asset/texture_asset.h"
#include "system/ui/frame_rate_readout.h"
#include "system/ui/text_layout.h"

#include "harness/check.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

UIText words(const std::string& said, UIText::Align align = UIText::Align::Left) {
    UIText text;
    text.text      = said;
    text.font      = FONT;
    text.pixelSize = 20.0f;  // Twice the font's baked height.
    text.align     = align;
    return text;
}

} // namespace

TEST("anchor, pivot, position, size and a share of the parent place an element, scaled with its canvas") {
    // Half the reference height, so a reference pixel is half a screen pixel.
    Screen screen(960, 540);
    const EntityId canvas = UI::canvas(screen.scene(), "HUD");
    const EntityId panel  = screen.image(canvas, topLeft({100.0f, 50.0f}, {800.0f, 400.0f}));

    UIElement corner;
    corner.anchor   = {1.0f, 1.0f};
    corner.pivot    = {1.0f, 1.0f};
    corner.position = {-20.0f, -10.0f};
    corner.size     = {100.0f, 60.0f};
    const EntityId inCorner = screen.image(panel, corner);

    UIElement half;
    half.relativeSize = {0.5f, 0.0f};
    half.size         = {0.0f, 40.0f};
    const EntityId band = screen.image(panel, half);

    // Its reference height is the screen's, so a reference pixel is a screen pixel.
    const EntityId nativeCanvas = UI::canvas(screen.scene(), "Native");
    const float    screenHeight = static_cast<float>(screen.frame.chrome.viewport.height);
    screen.scene().get<UICanvas>(nativeCanvas).referenceHeight = screenHeight;
    const EntityId native = screen.image(nativeCanvas, topLeft({100.0f, 50.0f}, {800.0f, 400.0f}));

    const UIDrawData& draw = screen.show();

    CHECK(screen.rectOf(panel).pos == glm::vec2(50.0f, 25.0f));
    CHECK(screen.rectOf(panel).size == glm::vec2(400.0f, 200.0f));
    // Its bottom right corner is 10 by 5 screen pixels in from the panel's.
    CHECK(screen.rectOf(inCorner).pos == glm::vec2(390.0f, 190.0f));
    CHECK(screen.rectOf(inCorner).size == glm::vec2(50.0f, 30.0f));
    CHECK(screen.rectOf(band).pos == glm::vec2(150.0f, 115.0f));
    CHECK(screen.rectOf(band).size == glm::vec2(200.0f, 20.0f));
    CHECK(screen.rectOf(native).pos == glm::vec2(100.0f, 50.0f));
    CHECK(screen.rectOf(native).size == glm::vec2(800.0f, 400.0f));
    REQUIRE(draw.quads.size() == 4);
    CHECK(draw.quads[1].rect == glm::vec4(390.0f, 190.0f, 440.0f, 220.0f));
}

TEST("canvases draw in sort order, and a later one of the same order draws on top") {
    Screen screen;
    Scene& scene = screen.scene();
    const glm::vec4 green(0.0f, 1.0f, 0.0f, 1.0f), red(1.0f, 0.0f, 0.0f, 1.0f), blue(0.0f, 0.0f, 1.0f, 1.0f);
    const EntityId top   = UI::canvas(scene, "Top", 5);
    const EntityId under = UI::canvas(scene, "Under", -1);
    const EntityId later = UI::canvas(scene, "Later", 5);
    screen.image(top, topLeft({0.0f, 0.0f}, {100.0f, 100.0f}), green);
    screen.image(under, topLeft({0.0f, 0.0f}, {100.0f, 100.0f}), red);
    screen.image(later, topLeft({0.0f, 0.0f}, {100.0f, 100.0f}), blue);

    const UIDrawData& draw = screen.show();

    REQUIRE(draw.quads.size() == 3);
    CHECK(draw.quads[0].top == red);
    CHECK(draw.quads[1].top == green);
    CHECK(draw.quads[2].top == blue);

    scene.get<UICanvas>(under).sortOrder = 9;
    screen.show();
    CHECK(draw.quads[2].top == red);
}

TEST("an image's tint, corners, border, gradient and picture reach the draw, scaled with the canvas") {
    Screen screen(960, 540);
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const TextureHandle wood  = screen.frame.resources.add(TextureAsset{}, "test:wood");
    const TextureHandle stone = screen.frame.resources.add(TextureAsset{}, "test:stone");

    const EntityId shaped = screen.image(
        canvas,
        topLeft({0.0f, 0.0f}, {200.0f, 100.0f}),
        {1.0f, 0.0f, 0.0f, 0.5f}
    );
    UIShape& shape = scene.get<UIImage>(shaped).shape;
    shape.cornerRadius = 8.0f;
    shape.borderWidth  = 2.0f;
    shape.borderColor  = {0.0f, 0.0f, 1.0f, 1.0f};
    shape.gradient     = true;
    shape.bottomColor  = {0.0f, 1.0f, 0.0f, 1.0f};
    screen.image(canvas, topLeft({0.0f, 200.0f}, {200.0f, 100.0f}), {0.2f, 0.4f, 0.6f, 1.0f});
    const EntityId planks = screen.image(canvas, topLeft({0.0f, 400.0f}, {200.0f, 100.0f}));
    const EntityId wall   = screen.image(canvas, topLeft({0.0f, 600.0f}, {200.0f, 100.0f}));
    scene.get<UIImage>(planks).texture = wood;
    scene.get<UIImage>(wall).texture   = stone;

    const UIDrawData& draw = screen.show();

    REQUIRE(draw.quads.size() == 4);
    const UIQuad& s = draw.quads[0];
    CHECK(s.top == glm::vec4(1.0f, 0.0f, 0.0f, 0.5f));
    CHECK(s.bottom == glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
    CHECK(s.border == glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
    // In screen pixels, which is half their size in reference pixels.
    CHECK(s.style == glm::vec3(4.0f, 1.0f, 0.0f));
    CHECK(draw.quads[1].bottom == draw.quads[1].top);
    CHECK(draw.quads[1].style.z == 0.0f);
    // A quad with a picture is marked as textured. A flat one samples no picture, whatever run it is in.
    CHECK(draw.quads[2].style.z == 1.0f);
    CHECK(draw.quads[3].style.z == 1.0f);
    for (const UIDrawCmd& cmd : draw.commands) {
        for (uint32_t q = cmd.firstQuad; q < cmd.firstQuad + cmd.quadCount; ++q) {
            if (q == 2) CHECK(cmd.image == wood);
            if (q == 3) CHECK(cmd.image == stone);
        }
    }
}

TEST("text lines up, wraps and kerns as measureText measures it") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const FontAsset& font = screen.frame.resources.get(screen.frame.resources.findByName<FontAsset>(FONT));
    auto label = [&](const glm::vec2& at, const glm::vec2& size, UIText text) {
        const EntityId id = screen.box(canvas, topLeft(at, size));
        scene.add(id, std::move(text));
        return id;
    };
    // Each glyph advances 20 at twice the baked size, and the pair "AV" is pulled 6 together.
    const float width = measureText(font, "AVA", 20.0f, false);
    CHECK(width == 54.0f);

    const EntityId left    = label({100.0f, 100.0f}, {200.0f, 40.0f}, words("AVA"));
    const UIDrawData& draw = screen.show();
    REQUIRE(draw.quads.size() == 3);
    // A glyph's ink starts 2 to the right of its pen. The baseline is 16 under the box's top, and the ink rises 16.
    CHECK(draw.quads[0].rect == glm::vec4(102.0f, 100.0f, 118.0f, 120.0f));
    CHECK(draw.quads[1].rect.x == 116.0f);
    CHECK(draw.quads[2].rect.x == 136.0f);
    CHECK(draw.quads[2].rect.x + 18.0f - draw.quads[0].rect.x + 2.0f == width);
    REQUIRE(draw.commands.size() == 1);
    CHECK(draw.commands[0].font == screen.frame.resources.findByName<FontAsset>(FONT));

    scene.get<UIText>(left).align = UIText::Align::Center;
    screen.show();
    CHECK(draw.quads[0].rect.x == 175.0f);
    scene.get<UIText>(left).align = UIText::Align::Right;
    screen.show();
    CHECK(draw.quads[0].rect.x == 248.0f);

    // In a box 40 high, centered by its height from ascent to descent, which is 20.
    scene.get<UIText>(left).valign = UIText::VAlign::Middle;
    screen.show();
    CHECK(draw.quads[0].rect.y == 110.0f);

    // It wraps at the last space that fits, onto a line 24 down. The space draws nothing.
    UIText wrapped = words("AAAA AAAA");
    scene.remove<UIText>(left);
    wrapped.wrap = true;
    label({100.0f, 100.0f}, {100.0f, 40.0f}, wrapped);
    screen.show();
    REQUIRE(draw.quads.size() == 8);
    CHECK(draw.quads[3].rect.y == 100.0f);
    CHECK(draw.quads[4].rect == glm::vec4(102.0f, 124.0f, 118.0f, 144.0f));
}

TEST("text in capitals draws each letter as its capital, the sharp s as two, and aligns and wraps as they measure") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const FontAsset& font = screen.frame.resources.get(screen.frame.resources.findByName<FontAsset>(FONT));
    CHECK(measureText(font, "stra\u00DFe", 20.0f, true) == measureText(font, "STRASSE", 20.0f, false));
    CHECK(measureText(font, "stra\u00DFe", 20.0f, false) == 120.0f);

    // ASS, three glyphs, at the right of the box.
    UIText right = words("a\u00DF", UIText::Align::Right);
    right.capitals = true;
    const EntityId first = screen.box(canvas, topLeft({100.0f, 100.0f}, {200.0f, 40.0f}));
    scene.add(first, right);
    const UIDrawData& draw = screen.show();
    REQUIRE(draw.quads.size() == 3);
    CHECK(draw.quads[0].rect.x == 242.0f);

    // As written it fits on one line; its capitals AA SSSS do not, and break at the space.
    UIText wrapped = words("aa \u00DF\u00DF");
    wrapped.wrap     = true;
    wrapped.capitals = true;
    scene.remove<UIText>(first);
    scene.add(screen.box(canvas, topLeft({100.0f, 100.0f}, {120.0f, 40.0f})), wrapped);
    screen.show();
    REQUIRE(draw.quads.size() == 6);
    CHECK(draw.quads[1].rect.y == 100.0f);
    CHECK(draw.quads[2].rect == glm::vec4(102.0f, 124.0f, 118.0f, 144.0f));
}

TEST("setText writes the words of an entity's text, and changes nothing on an entity without one") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const EntityId line   = screen.box(canvas, topLeft({100.0f, 100.0f}, {200.0f, 40.0f}));
    scene.add(line, words("AV"));
    setText(scene, line, "VA");
    CHECK(scene.get<UIText>(line).text == "VA");

    const EntityId bare = screen.box(canvas, topLeft({100.0f, 200.0f}, {200.0f, 40.0f}));
    setText(scene, bare, "VA");
    CHECK(!scene.has<UIText>(bare));
    setText(scene, EntityId{}, "VA");
}

TEST("text's shadow is drawn under it, a sixteenth of its height down and right") {
    Screen screen;
    const EntityId canvas = UI::canvas(screen.scene(), "HUD");
    UIText text = words("AV");
    text.shadow = {0.0f, 0.0f, 0.0f, 0.5f};
    const EntityId id = screen.box(canvas, topLeft({100.0f, 100.0f}, {200.0f, 40.0f}));
    screen.scene().add(id, text);

    const UIDrawData& draw = screen.show();

    REQUIRE(draw.quads.size() == 4);
    CHECK(draw.quads[0].top == text.shadow);
    CHECK(draw.quads[0].rect.x == draw.quads[2].rect.x + 1.25f);
    CHECK(draw.quads[0].rect.y == draw.quads[2].rect.y + 1.25f);
    CHECK(draw.quads[2].top == text.color);
}

TEST("a stack lays its children out in a column or a row, a hidden child closing up") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const EntityId column = UI::column(scene, canvas, topLeft({100.0f, 100.0f}, {300.0f, 500.0f}), 10.0f);
    std::vector<EntityId> rows;
    for (const float high : {40.0f, 60.0f, 30.0f}) {
        rows.push_back(screen.image(column, topLeft({0.0f, 0.0f}, {200.0f, high})));
    }
    const EntityId row = UI::row(scene, canvas, topLeft({100.0f, 700.0f}, {300.0f, 50.0f}), 5.0f);
    std::vector<EntityId> icons;
    for (const float wide : {50.0f, 60.0f, 30.0f}) {
        icons.push_back(screen.image(row, topLeft({0.0f, 0.0f}, {wide, 50.0f})));
    }

    screen.show();
    CHECK(screen.rectOf(rows[0]).pos == glm::vec2(100.0f, 100.0f));
    CHECK(screen.rectOf(rows[1]).pos == glm::vec2(100.0f, 150.0f));
    CHECK(screen.rectOf(rows[2]).pos == glm::vec2(100.0f, 220.0f));
    CHECK(screen.rectOf(icons[1]).pos == glm::vec2(155.0f, 700.0f));
    CHECK(screen.rectOf(icons[2]).pos == glm::vec2(220.0f, 700.0f));

    setHidden(scene, rows[1], true);
    scene.get<UIElement>(icons[0]).opacity = 0.0f;
    screen.show();
    CHECK(screen.rectOf(rows[2]).pos == glm::vec2(100.0f, 150.0f));
    CHECK(screen.rectOf(icons[2]).pos == glm::vec2(165.0f, 700.0f));
}

TEST("ten thousand elements nested in one another are laid out, the innermost where its parents put it and measured by a scroll view around them") {
    constexpr int DEPTH = 10000;
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const EntityId view   = screen.box(canvas, topLeft({0.0f, 0.0f}, {200.0f, 100.0f}));
    scene.add(view, UIScroll{});
    EntityId inner = view;
    for (int i = 0; i < DEPTH; ++i) inner = screen.box(inner, topLeft({1.0f, 0.0f}, {200.0f, 100.0f}));
    const EntityId leaf = screen.image(inner, topLeft({0.0f, 2.0f}, {10.0f, 10.0f}));

    screen.show();
    CHECK(screen.rectOf(leaf).pos == glm::vec2(static_cast<float>(DEPTH), 2.0f));
    CHECK(scene.get<UIScroll>(view).contentSize == glm::vec2(static_cast<float>(DEPTH) + 10.0f, 12.0f));
}

TEST("opacity multiplies down a subtree, and a hidden or faded-out subtree draws nothing") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const EntityId panel  = screen.image(canvas, topLeft({0.0f, 0.0f}, {400.0f, 400.0f}));
    const EntityId inner  = screen.image(
        panel,
        topLeft({10.0f, 10.0f}, {300.0f, 300.0f}),
        {1.0f, 1.0f, 1.0f, 0.8f}
    );
    const EntityId label = screen.box(inner, topLeft({0.0f, 0.0f}, {300.0f, 40.0f}));
    scene.add(label, words("A"));
    scene.get<UIImage>(inner).shape.borderWidth = 1.0f;
    scene.get<UIElement>(panel).opacity = 0.5f;
    scene.get<UIElement>(inner).opacity = 0.5f;

    const UIDrawData& draw = screen.show();

    REQUIRE(draw.quads.size() == 3);
    CHECK(draw.quads[0].top.w == 0.5f);
    CHECK(draw.quads[1].top.w == 0.2f);
    CHECK(draw.quads[1].border.w == 0.25f);
    CHECK(draw.quads[2].top.w == 0.25f);

    setHidden(scene, inner, true);
    screen.show();
    CHECK(draw.quads.size() == 1);
    setHidden(scene, inner, false);
    scene.get<UIElement>(panel).opacity = 0.0f;
    screen.show();
    CHECK(draw.quads.empty());
}

TEST("a world on its way in covers the game's screen: its canvases still draw, nothing on them is pressed, and the pointer is taken") {
    Screen screen;
    Scene& world = screen.scene();
    const glm::vec4 red(1.0f, 0.0f, 0.0f, 1.0f);
    const EntityId hud    = UI::canvas(world, "HUD");
    const EntityId button = UI::button(world, hud, topLeft({0.0f, 0.0f}, {200.0f, 100.0f}), "");
    world.get<UIButton>(button).normalColor = red;
    screen.show();

    screen.frame.sceneChange.coverUntilReady();
    screen.frame.sceneChange.update(screen.frame);
    screen.click({100.0f, 50.0f});

    CHECK(holdsColor(*screen.frame.ui, red));
    CHECK(glyphsIn(*screen.frame.ui) == 0);
    CHECK(screen.clicks.empty());
    CHECK(screen.frame.input.pointerOverUI());
}

TEST("under the splash no canvas is hovered or pressed, though the world beneath is ready, and once it has gone they are") {
    Screen screen;
    Scene& world = screen.scene();
    const EntityId hud = UI::canvas(world, "HUD");
    UI::button(world, hud, topLeft({0.0f, 0.0f}, {200.0f, 100.0f}), "");

    screen.frame.sceneChange.setSplashShows(true);
    screen.click({100.0f, 50.0f});
    CHECK(screen.clicks.empty());
    CHECK(screen.frame.input.pointerOverUI());

    screen.frame.sceneChange.setSplashShows(false);
    screen.click({100.0f, 50.0f});
    CHECK(screen.clicks.size() == 1u);
}

TEST("the game's screen is not laid out over a view the host has taken from it") {
    Screen screen;
    Scene& world = screen.scene();
    const glm::vec4 red(1.0f, 0.0f, 0.0f, 1.0f);
    const EntityId hud = UI::canvas(world, "HUD");
    // Away from the pointer, so it shows its normal color.
    const EntityId button = UI::button(world, hud, topLeft({600.0f, 400.0f}, {200.0f, 100.0f}), "");
    world.get<UIButton>(button).normalColor = red;

    screen.frame.chrome.viewTaken = true;
    CHECK(!holdsColor(screen.show(), red));
    screen.frame.chrome.viewTaken = false;
    CHECK(holdsColor(screen.show(), red));
}

TEST("the frame rate reads out at the top right of the game's screen while its debug view shows, and not while a host authors") {
    Screen screen;
    addEngineFont(screen.frame.resources);
    DebugDraw draw;
    screen.frame.debug = &draw;
    CHECK(glyphsIn(screen.show()) == 0);

    draw.setShown(DebugCategory::FrameRate, true);
    screen.showASecond();
    const UIDrawData& shown = screen.show();
    REQUIRE(glyphsIn(shown) > 0);
    // Its shadow falls a little past the inset.
    const float inset = FrameRateReadout::INSET;
    for (const UIQuad& quad : shown.quads) {
        if (quad.top != glm::vec4(1.0f)) continue;
        CHECK(quad.rect.y >= inset);
        CHECK(quad.rect.z <= 1920.0f - inset);
        CHECK(quad.rect.z > 1920.0f / 2.0f);
    }

    screen.frame.chrome.authoring = true;
    CHECK(glyphsIn(screen.show()) == 0);
}
