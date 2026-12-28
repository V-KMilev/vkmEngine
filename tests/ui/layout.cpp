// Where each element lands, what each quad carries and the order they are drawn in.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "core/cursor_asks.h"
#include "core/frame/arrival/scene_change.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_key_binding.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_stack.h"
#include "ecs/component/ui/ui_text.h"
#include "resource/asset/texture_asset.h"
#include "system/ui/text_layout.h"

#include "harness/check.h"
#include "harness/scratch.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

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

TEST("anchor, pivot, position, size and a share of the parent place an element, scaled with its canvas, which a view too narrow for it draws whole") {
    // Half the reference height, and room for the reference width, so a reference pixel is half a screen pixel.
    Screen screen(960, 540);
    const EntityId canvas = UI::canvas(screen.scene(), "HUD");
    screen.scene().get<UICanvas>(canvas).referenceWidth = 1680.0f;
    const EntityId panel = screen.image(canvas, topLeft({100.0f, 50.0f}, {800.0f, 400.0f}));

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

    // Not scaled, so a reference pixel is a screen pixel.
    const EntityId nativeCanvas = UI::canvas(screen.scene(), "Native");
    screen.scene().get<UICanvas>(nativeCanvas).referenceHeight = 0.0f;
    const EntityId native = screen.image(nativeCanvas, topLeft({100.0f, 50.0f}, {800.0f, 400.0f}));

    // A quarter of the reference width, so a reference pixel is a quarter of a screen pixel.
    const EntityId wideCanvas = UI::canvas(screen.scene(), "Menu");
    screen.scene().get<UICanvas>(wideCanvas).referenceWidth = 3840.0f;
    const EntityId wide = screen.image(wideCanvas, topLeft({100.0f, 50.0f}, {800.0f, 400.0f}));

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
    CHECK(screen.rectOf(wide).pos == glm::vec2(25.0f, 12.5f));
    CHECK(screen.rectOf(wide).size == glm::vec2(200.0f, 100.0f));
    REQUIRE(draw.quads.size() == 5);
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

TEST("text lines up and wraps as it measures, kerned, and in capitals with a sharp s as two letters") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    const FontAsset& font = screen.frame.resources.get(screen.frame.resources.findByName<FontAsset>(FONT));
    // Each glyph advances 20 at twice the baked size, and the pair "AV" is pulled 6 together.
    const float width = measureText(font, "AVA", 20.0f, false);
    CHECK(width == 54.0f);
    CHECK(measureText(font, "stra\u00DFe", 20.0f, true) == measureText(font, "STRASSE", 20.0f, false));
    CHECK(measureText(font, "stra\u00DFe", 20.0f, false) == 120.0f);

    const EntityId label = screen.box(canvas, topLeft({100.0f, 100.0f}, {200.0f, 40.0f}));
    scene.add(label, words("AVA"));
    const UIDrawData& draw = screen.show();
    REQUIRE(draw.quads.size() == 3);
    // A glyph's ink starts 2 to the right of its pen. The baseline is 16 under the box's top, and the ink rises 16.
    CHECK(draw.quads[0].rect == glm::vec4(102.0f, 100.0f, 118.0f, 120.0f));
    CHECK(draw.quads[1].rect.x == 116.0f);
    CHECK(draw.quads[2].rect.x == 136.0f);
    CHECK(draw.quads[2].rect.x + 18.0f - draw.quads[0].rect.x + 2.0f == width);
    REQUIRE(draw.commands.size() == 1);
    CHECK(draw.commands[0].font == screen.frame.resources.findByName<FontAsset>(FONT));

    scene.get<UIText>(label).align = UIText::Align::Center;
    screen.show();
    CHECK(draw.quads[0].rect.x == 175.0f);
    scene.get<UIText>(label).align = UIText::Align::Right;
    screen.show();
    CHECK(draw.quads[0].rect.x == 248.0f);

    // In a box 40 high, centered by its height from ascent to descent, which is 20.
    scene.get<UIText>(label).valign = UIText::VAlign::Middle;
    screen.show();
    CHECK(draw.quads[0].rect.y == 110.0f);

    // ASS, three glyphs.
    scene.get<UIText>(label).text     = "a\u00DF";
    scene.get<UIText>(label).capitals = true;
    screen.show();
    REQUIRE(draw.quads.size() == 3);
    CHECK(draw.quads[0].rect.x == 242.0f);

    // Each wraps at the last space that fits, onto a line 24 down, and the space draws nothing. The second would fit as it is written, but not as AA SSSS.
    struct Wrapped {
        const char* text;
        bool        capitals;
        float       width;
        size_t      firstLine;  ///< Its glyphs on the first line.
        size_t      glyphs;
    };
    for (const Wrapped& row : {Wrapped{"AAAA AAAA", false, 100.0f, 4, 8}, Wrapped{"aa \u00DF\u00DF", true, 120.0f, 2, 6}}) {
        std::printf("  %s\n", row.text);
        UIText wrapped = words(row.text);
        wrapped.wrap     = true;
        wrapped.capitals = row.capitals;
        scene.get<UIText>(label) = wrapped;
        scene.get<UIElement>(label).size.x = row.width;
        screen.show();
        REQUIRE(draw.quads.size() == row.glyphs);
        CHECK(draw.quads[row.firstLine - 1].rect.y == 100.0f);
        CHECK(draw.quads[row.firstLine].rect == glm::vec4(102.0f, 124.0f, 118.0f, 144.0f));
    }
}

TEST("a stack lays its children out in a column or a row, a hidden child closing up, and gives one its share once") {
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

    // Half as wide as the row, and as high.
    UIElement& half = scene.get<UIElement>(icons[1]);
    half.size         = {0.0f, 0.0f};
    half.relativeSize = {0.5f, 1.0f};
    screen.show();
    CHECK(screen.rectOf(icons[1]).size == glm::vec2(150.0f, 50.0f));
    CHECK(screen.rectOf(icons[2]).pos == glm::vec2(255.0f, 700.0f));
}

TEST("an element that fits is as large as its words or its children, with its size around them, in the frame in which they change") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId canvas = UI::canvas(scene, "HUD");
    using Fit = UIElement::Fit;
    const auto part = [](Fit fit, const glm::vec2& size, const glm::vec2& share = {0.0f, 0.0f}) {
        UIElement element = topLeft({0.0f, 0.0f}, size);
        element.relativeSize = share;
        element.fit          = fit;
        return element;
    };

    // A key in its frame, what it does and a picture, in a row held at its right end. A letter is 20 wide and 20 high.
    UIElement held = part(Fit::Width, {0.0f, 50.0f});
    held.anchor.x = 1.0f;
    held.pivot.x  = 1.0f;
    const EntityId row  = UI::row(scene, canvas, held, 10.0f);
    const EntityId key  = screen.image(row, part(Fit::Both, {24.0f, 16.0f}));
    const EntityId says = screen.box(row, part(Fit::Width, {0.0f, 20.0f}));
    const EntityId icon = screen.image(row, part(Fit::None, {30.0f, 30.0f}));
    scene.add(key, UIKeyBinding{"Jump"});
    scene.add(key, words("", UIText::Align::Center));
    scene.add(says, words("JUMP"));
    screen.frame.input.setActions({{"Jump", {InputBinding::key(Key::J)}}});
    screen.show();
    CHECK(screen.rectOf(key).size == glm::vec2(44.0f, 36.0f));
    CHECK(screen.rectOf(says).size == glm::vec2(80.0f, 20.0f));
    CHECK(screen.rectOf(icon).pos.x == 1890.0f);
    CHECK(screen.rectOf(row).pos.x == 1746.0f);

    screen.frame.input.setActions({{"Jump", {InputBinding::key(Key::F12)}}});
    scene.get<UIText>(says).text.clear();
    screen.show();
    CHECK(screen.rectOf(key).size.x == 84.0f);
    CHECK(screen.rectOf(says).size.x == 0.0f);
    CHECK(screen.rectOf(row).pos.x == 1786.0f);

    // A note in a list that scrolls, an eighth of the screen wide. Ten letters fit into a line of it, and the next line is 24 lower.
    const EntityId view = screen.box(canvas, part(Fit::None, {0.0f, 50.0f}, {0.125f, 0.0f}));
    const EntityId list = screen.image(view, part(Fit::Height, {0.0f, 20.0f}, {1.0f, 0.0f}));
    const EntityId note = screen.image(list, part(Fit::Height, {0.0f, 16.0f}, {1.0f, 0.0f}));
    const EntityId text = screen.box(note, part(Fit::Height, {-32.0f, 0.0f}, {1.0f, 0.0f}));
    const EntityId bar  = screen.image(note, part(Fit::None, {4.0f, 0.0f}, {0.0f, 0.5f}));
    UIText wrapped = words("AAAA AAAA AAAA");
    wrapped.wrap = true;
    scene.add(text, wrapped);
    scene.add(view, UIScroll{});
    scene.add(list, UIStack{});
    screen.show();
    CHECK(screen.rectOf(text).size == glm::vec2(208.0f, 44.0f));
    CHECK(screen.rectOf(note).size == glm::vec2(240.0f, 60.0f));
    CHECK(screen.rectOf(bar).size == glm::vec2(4.0f, 30.0f));
    CHECK(scene.get<UIScroll>(view).range().y == 30.0f);

    const uint64_t before = allocations();
    screen.show();
    CHECK(allocations() == before);
    CHECK(screen.rectOf(note).size.y == 60.0f);
}

TEST("opacity multiplies down a subtree, and what is hidden or faded out draws nothing and takes no click") {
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

    // A pausing menu that is hidden frees no cursor either, and is back as it was once it shows.
    scene.get<UICanvas>(canvas).pausesGame = true;
    const EntityId button = UI::button(scene, canvas, topLeft({0.0f, 500.0f}, {200.0f, 100.0f}), "");
    for (const bool hidden : {true, false}) {
        std::printf("  %s\n", hidden ? "hidden" : "shown");
        setHidden(scene, canvas, hidden);
        // A click lands on what the last frame laid out.
        screen.show();
        screen.click({100.0f, 550.0f});
        CHECK(draw.quads.empty() == hidden);
        CHECK(screen.clicks.empty() == hidden);
        CHECK(screen.frame.cursor.menu != hidden);
        CHECK(screen.rectOf(button).size == (hidden ? glm::vec2(0.0f) : glm::vec2(200.0f, 100.0f)));
    }
}

TEST("under the splash, or while a world is on its way in, the canvases still draw and nothing on them is pressed") {
    Screen screen;
    Scene& world = screen.scene();
    const glm::vec4 red(1.0f, 0.0f, 0.0f, 1.0f);
    const EntityId hud    = UI::canvas(world, "HUD");
    const EntityId button = UI::button(world, hud, topLeft({0.0f, 0.0f}, {200.0f, 100.0f}), "");
    world.get<UIButton>(button).normalColor = red;
    const auto checkCovered = [&](const char* cover) {
        std::printf("  %s\n", cover);
        screen.clicks.clear();
        screen.click({100.0f, 50.0f});
        CHECK(holdsColor(*screen.frame.ui, red));
        CHECK(screen.clicks.empty());
        CHECK(screen.frame.input.pointerOverUI());
    };
    screen.show();

    screen.frame.sceneChange.setSplashCovers(true);
    checkCovered("the splash");
    screen.frame.sceneChange.setSplashCovers(false);
    screen.click({100.0f, 50.0f});
    CHECK(screen.clicks.size() == 1);

    screen.frame.sceneChange.coverUntilReady();
    screen.frame.sceneChange.update(screen.frame);
    checkCovered("a world on its way in");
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

TEST("a screen that the host keeps faint draws at a quarter under the others, and stops the pointer only for the host to ask") {
    Screen screen;
    Scene& scene = screen.scene();
    const EntityId hud  = UI::canvas(scene, "HUD");
    const EntityId menu = UI::canvas(scene, "Menu", 1);
    scene.get<UICanvas>(menu).pausesGame = true;
    const EntityId score   = screen.image(hud, topLeft({100.0f, 100.0f}, {200.0f, 100.0f}));
    const EntityId play    = screen.image(menu, topLeft({200.0f, 100.0f}, {200.0f, 100.0f}));
    const UIDrawData& draw = screen.show();
    // The menu hides the HUD that it is over.
    CHECK(draw.quads.size() == 1);

    screen.frame.chrome.faintScreens = {menu};
    screen.show();
    REQUIRE(draw.quads.size() == 2);
    CHECK(draw.quads[0].top.w == 0.25f);
    CHECK(draw.quads[1].top.w == 1.0f);
    CHECK(screen.rectOf(play).pos == glm::vec2(200.0f, 100.0f));

    screen.pointAt({350.0f, 150.0f});
    screen.show();
    CHECK(!draw.pointerTarget);
    CHECK(draw.faintTarget == play);
    // Where the two overlap.
    screen.pointAt({250.0f, 150.0f});
    screen.show();
    CHECK(draw.pointerTarget == score);
}
