// A field the player types into: its focus, its text, its caret and Enter.

#include <algorithm>
#include <cstdio>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "core/input_map.h"
#include "core/frame/ui_events.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_text_field.h"
#include "system/ui/ui_text_fields.h"

#include "harness/check.h"
#include "harness/screen.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;
using namespace Vkm::Platform;

namespace {

constexpr float LETTER = 20.0f;  ///< The test font's advance at the field's text size.

UI::Style fieldStyle() {
    UI::Style style;
    style.font     = FONT;
    style.textSize = LETTER;
    return style;
}

struct Form {
    Screen                     screen;
    EntityId                   canvas;
    EntityId                   field;
    std::vector<UISubmitEvent> submits;

    explicit Form(std::string words) {
        const UI::Style style = fieldStyle();

        screen.frame.input.setActions({{"Jump", {InputBinding::key(Key::Space)}}});
        screen.frame.events.subscribe<UISubmitEvent>([this](const UISubmitEvent& e) { submits.push_back(e); });
        canvas = UI::canvas(screen.scene(), "Join");
        field  = UI::textField(screen.scene(), canvas, topLeft({100.0f, 100.0f}, {400.0f, 40.0f}), words, style);
        screen.show();
    }

    const TextFocus&   focus() { return screen.scene().state<TextFocus>(); }
    bool               focused() { return focus().field == field; }
    const std::string& text() { return screen.scene().get<UIText>(field).text; }
    const UIElement&   caret() { return screen.scene().get<UIElement>(screen.scene().get<UITextField>(field).caret); }

    // Hold the key down for a frame, typing the character with it, then let it go for one.
    void tap(Key key, char32_t typed = 0) {
        screen.mouse.setKey(key, true);
        if (typed != 0) screen.mouse.addText(typed);
        screen.show();
        screen.mouse.setKey(key, false);
        screen.show();
    }
};

} // namespace

TEST("the keys type into the text field that has the focus and reach no action until it loses it, and Enter sends its text") {
    Form form("AB");
    Scene& scene     = form.screen.scene();
    InputMap& input  = form.screen.frame.input;
    InputState& keys = form.screen.mouse;
    CHECK(form.caret().opacity == 0.0f);
    form.screen.click({100.0f + LETTER * 1.25f, 120.0f});
    CHECK(form.focused());
    CHECK(form.focus().caretAt == 1);
    CHECK(form.caret().opacity == 1.0f);
    CHECK(form.caret().position.x == LETTER);

    keys.setKey(Key::Space, true);
    keys.addText(U' ');
    form.screen.show();
    CHECK(form.text() == "A B");
    CHECK(form.caret().position.x == 2.0f * LETTER);
    CHECK(!input.held("Jump"));
    keys.setKey(Key::Space, false);
    form.screen.show();

    form.tap(Key::Backspace);
    form.tap(Key::Delete);
    CHECK(form.text() == "A");
    form.tap(Key::Home);
    form.tap(Key::Z, U'z');
    form.tap(Key::End);
    form.tap(Key::Left);
    form.tap(Key::Y, U'y');
    CHECK(form.text() == "zyA");

    // Full at five characters, however many bytes each is.
    scene.get<UITextField>(form.field).maxLength = 5;
    for (const char32_t typed : {U'\u00E9', U'\u00E9', U'b'}) keys.addText(typed);
    form.screen.show();
    CHECK(form.text() == "zy\u00E9\u00E9A");
    form.tap(Key::Backspace);
    form.tap(Key::D, U'd');
    CHECK(form.text() == "zy\u00E9dA");

    form.tap(Key::Enter);
    REQUIRE(form.submits.size() == 1);
    CHECK(form.submits[0].entity == form.field);
    CHECK(form.submits[0].text == "zy\u00E9dA");
    CHECK(form.focused());

    // The game may give the focus to another field.
    const UIElement below = topLeft({100.0f, 200.0f}, {400.0f, 40.0f});
    const EntityId  other = UI::textField(scene, form.canvas, below, "B", fieldStyle());
    form.screen.show();
    focusField(scene, other);
    form.tap(Key::C, U'c');
    CHECK(!form.focused());
    CHECK(form.text() == "zy\u00E9dA");
    CHECK(scene.get<UIText>(other).text == "Bc");

    const std::pair<const char*, std::function<void()>> losses[] = {
        {"Escape", [&] { form.tap(Key::Escape); }},
        {"a click elsewhere", [&] { form.screen.click({900.0f, 900.0f}); }},
        {"hiding it", [&] {
            setHidden(scene, form.canvas, true);
            form.screen.show();
        }},
    };
    for (const auto& [loss, lose] : losses) {
        std::printf("  %s\n", loss);
        form.screen.click(form.screen.middleOf(form.field));
        CHECK(form.focused());
        lose();
        CHECK(!form.focused());
        keys.setKey(Key::Space, true);
        form.screen.show();
        CHECK(input.held("Jump"));
        keys.setKey(Key::Space, false);
        form.screen.show();
    }
}

TEST("a key held down as a text field takes the focus is let go, and types nothing until it is pressed again, nor does the press that asked for the field") {
    Form form("");
    InputMap& input  = form.screen.frame.input;
    InputState& keys = form.screen.mouse;
    keys.setKey(Key::Space, true);
    form.screen.show();
    REQUIRE(input.held("Jump"));

    // The game opens the field at the press of T, which is typed in the same frame.
    keys.setKey(Key::T, true);
    keys.addText(U't');
    focusField(form.screen.scene(), form.field);
    form.screen.show();
    CHECK(form.text().empty());
    form.screen.show();
    CHECK(!input.held("Jump"));
    keys.addText(U't');
    form.screen.show();
    CHECK(form.text().empty());

    keys.setKey(Key::T, false);
    form.screen.show();
    form.tap(Key::T, U't');
    CHECK(form.text() == "t");
    // Still down as the field lets the keys go, the press stays spent.
    form.tap(Key::Escape);
    CHECK(!input.held("Jump"));
}

TEST("a line wider than its text field is cut at its sides: it shows its start, and scrolls no further than the caret needs while the field has the focus") {
    Form form("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    const float room = 400.0f;
    const auto drawn = [&] {
        const UIDrawData& draw = form.screen.show();
        const auto letter = [](const UIQuad& q) { return q.style.x == UI_TEXT_MARK; };
        const auto first = std::find_if(draw.quads.begin(), draw.quads.end(), letter);
        REQUIRE(first != draw.quads.end());
        // The ink is a tenth of the font's height right of the pen.
        return first->rect.x - LETTER * 0.1f - 100.0f;
    };
    const auto cutTo = [&] {
        const auto cut = [](const UIDrawCmd& run) { return static_cast<bool>(run.font); };
        const UIDrawData& draw = form.screen.show();
        const auto run = std::find_if(draw.commands.begin(), draw.commands.end(), cut);
        REQUIRE(run != draw.commands.end());
        return glm::vec2(run->clip.pos.x, run->clip.max().x);
    };
    // The font kerns an A before a V only, so every letter is LETTER wide.
    const float line = 26.0f * LETTER;
    CHECK(drawn() == 0.0f);
    CHECK(cutTo() == glm::vec2(100.0f, 100.0f + room));

    form.screen.click({100.0f + room - 1.0f, 120.0f});
    CHECK(form.focus().caretAt == 20);
    CHECK(drawn() == 0.0f);
    form.tap(Key::End);
    CHECK(drawn() == room - line);
    CHECK(form.caret().position.x == room);
    // Two steps left are in sight already.
    form.tap(Key::Left);
    form.tap(Key::Left);
    CHECK(drawn() == room - line);
    CHECK(form.caret().position.x == room - 2.0f * LETTER);
    // A click lands on the letter that shows there.
    form.screen.click({100.0f + LETTER * 0.25f, 120.0f});
    CHECK(form.focus().caretAt == 6);
    form.tap(Key::Home);
    CHECK(drawn() == 0.0f);

    form.tap(Key::End);
    form.tap(Key::Escape);
    CHECK(drawn() == 0.0f);
    form.screen.scene().get<UIText>(form.field).text = "AB";
    CHECK(cutTo().y > 100.0f + room);
}
