// The editor's controls, where a control has a behavior to test.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "ecs/scene.h"
#include "ui/style/editor_style.h"
#include "ui/value_widgets.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"

#include "editor/desk.h"
#include "harness/check.h"
#include "harness/text.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

struct Seen {
    ImVec2 min;
    ImVec2 max;

    void look() {
        min = ImGui::GetItemRectMin();
        max = ImGui::GetItemRectMax();
    }
    ImVec2 center() const { return ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f); }
};

template <typename Draw>
void click(Pointer& pointer, const ImVec2& at, Draw&& draw) {
    pointer.moveTo({at.x, at.y});
    pointer.frame(draw);
    pointer.button(true);
    pointer.frame(draw);
    pointer.button(false);
    pointer.frame(draw);
}

// A sectioned picker in an open popup, with the keyboard navigation on, as in the editor.
struct OpenPicker {
    Pointer         pointer;
    SectionedPicker offer;
    SectionedPicker picker;
    std::string     chosen;
    bool            open = false;

    explicit OpenPicker(SectionedPicker offered) : offer(std::move(offered)) {
        applyEditorTheme(1.0f);
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        pointer.frame([] { ImGui::OpenPopup("##picker"); });
        frame();
        frame();
    }

    void draw() {
        if (ImGui::BeginPopup("##picker")) {
            const auto gather = [&](SectionedPicker& emptied) { emptied = offer; };
            const PickerItem* picked = sectionedPicker(picker, "Search", "makes it", gather);
            if (picked) chosen = picked->label;
            ImGui::EndPopup();
        }
        open = ImGui::IsPopupOpen("##picker");
    }

    void frame() { pointer.frame([&] { draw(); }); }

    void press(ImGuiKey key) {
        pointer.key(key, true);
        frame();
        pointer.key(key, false);
        frame();
    }
};

SectionedPicker lightsAndShapes() {
    SectionedPicker offer;
    offer.sections = {"Lights", "Shapes"};
    offer.items    = {
        {"Cube", EditorIcon::Cube, 1, 0, {}},
        {"Sun", EditorIcon::LightDir, 0, 0, {}},
        {"Cone", EditorIcon::Cone, 1, 0, {}}
    };
    return offer;
}

const ImGuiWindow* childWindow(const char* name) {
    for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
        if (std::string(window->Name).find(name) != std::string::npos) return window;
    }
    return nullptr;
}

} // namespace

TEST("a checkbox is a box smaller than its row, flipped by a click on it or on its label") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    bool  bare    = false;
    bool  named   = false;
    int   flips   = 0;
    float field   = 0.0f;
    Seen  bareBox;
    Seen  namedBox;
    const auto draw = [&] {
        field = ImGui::GetFrameHeight();
        if (checkbox("##bare", &bare)) ++flips;
        bareBox.look();
        if (checkbox("Named", &named)) ++flips;
        namedBox.look();
    };
    pointer.frame(draw);

    CHECK(bareBox.height() == field);
    CHECK(bareBox.width() < field);
    CHECK(namedBox.width() > bareBox.width());

    click(pointer, bareBox.center(), draw);
    CHECK(bare);
    CHECK(!named);
    CHECK(flips == 1);

    // The far end of the label, well past the box.
    click(pointer, ImVec2(namedBox.max.x - 2.0f, namedBox.center().y), draw);
    CHECK(named);
    CHECK(flips == 2);

    click(pointer, bareBox.center(), draw);
    CHECK(!bare);
    CHECK(flips == 3);
}

TEST("a search field's cross empties it, and the field stays the last item for its caller") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    char needle[32] = "torch";
    int  changes    = 0;
    Seen field;
    const auto draw = [&] {
        if (searchField("##search", needle, sizeof(needle), 300.0f)) ++changes;
        field.look();
    };
    pointer.frame(draw);
    CHECK(field.width() == 300.0f);

    // The cross fills a square at the field's right end.
    click(pointer, ImVec2(field.max.x - field.height() * 0.5f, field.center().y), draw);
    CHECK(needle[0] == '\0');
    CHECK(changes == 1);
    CHECK(field.width() == 300.0f);
}

TEST("a remove cross drawn in a group stands at its row's right end, where a click presses it") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    int   presses = 0;
    float right   = 0.0f;
    Seen  cross;
    const auto draw = [&] {
        // A label's column, then the row's values as one group, as in a curve's key rows.
        ImGui::Dummy(ImVec2(120.0f, ImGui::GetFrameHeight()));
        ImGui::SameLine();
        ImGui::BeginGroup();
        float time = 0.5f;
        ImGui::SetNextItemWidth(100.0f);
        dragFloat(&time, {"##time", 0.0f, 1.0f, 0.01f});
        if (removeButton("remove", "Remove this key")) ++presses;
        cross.look();
        ImGui::EndGroup();
        right = ImGui::GetCurrentWindow()->ContentRegionRect.Max.x;
    };
    pointer.frame(draw);
    CHECK(cross.max.x == right);
    CHECK(cross.width() == ImGui::GetFrameHeight());

    click(pointer, cross.center(), draw);
    CHECK(presses == 1);
}

TEST("an item centered in its row stands in the middle of what is left of it from the cursor, and one wider than that starts there") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float from = 0.0f;
    float room = 0.0f;
    Seen  item;
    const auto center = [&](float width) {
        pointer.frame([&] {
            ImGui::Indent(40.0f);
            from = ImGui::GetCursorScreenPos().x;
            room = ImGui::GetContentRegionAvail().x;
            centerNextItem(width);
            ImGui::Dummy(ImVec2(width, 10.0f));
            item.look();
            ImGui::Unindent(40.0f);
        });
    };
    center(200.0f);
    // Within a pixel, because an item stands on a whole one.
    CHECK(std::abs(item.center().x - (from + room * 0.5f)) <= 1.0f);
    center(Pointer::WIDTH * 2.0f);
    CHECK(item.min.x == from);
}

TEST("a color shows the hex that the screen has for it beside its swatch while it is inside 0 to 1, and none past 1") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float lamp[3] = {1.0f, 0.8f, 0.56f};
    float glow[3] = {4.0f, 1.0f, 0.5f};
    std::string shown;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        ImGui::SetNextItemWidth(240.0f);
        colorField("##lamp", lamp, 3, ColorOf::Light);
        ImGui::SetNextItemWidth(240.0f);
        colorField("##panel", lamp, 3, ColorOf::Screen);
        ImGui::SetNextItemWidth(240.0f);
        colorField("##glow", glow, 3, ColorOf::Light);
        shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    CHECK(shown.find("#FFE7C5") != std::string::npos);
    CHECK(shown.find("#FFCC8F") != std::string::npos);
    // The glow has none, though its red of 4 could be clipped to 1.
    CHECK(std::count(shown.begin(), shown.end(), '#') == 2);
}

TEST("a hex code typed for a light is stored as the light that shows it and one for the UI as it is, and a color that is only shown keeps its numbers") {
    const auto typed = [](std::vector<float> color, ColorOf of) {
        Pointer pointer;
        applyEditorTheme(1.0f);
        const std::vector<float> was = color;
        Seen swatch;
        const auto draw = [&] {
            ImGui::SetNextItemWidth(240.0f);
            colorField("##color", color.data(), static_cast<int>(color.size()), of);
            swatch.look();
        };
        pointer.frame(draw);
        click(pointer, swatch.center(), draw);
        pointer.frame(draw);
        CHECK(color == was);

        ImGuiContext& g = *ImGui::GetCurrentContext();
        CHECK(g.OpenPopupStack.Size == 1);
        if (g.OpenPopupStack.Size != 1) return color;
        ImGui::ActivateItemByID(g.OpenPopupStack[0].Window->GetID("##hex"));
        g.NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        pointer.frame(draw);
        ImGui::GetIO().AddInputCharactersUTF8("#808000");
        pointer.frame(draw);
        return color;
    };
    const std::vector<float> lamp = typed({0.9f, 0.7f, 0.3f}, ColorOf::Light);
    CHECK_NEAR(lamp[0], 0.21586f, 1e-5f);
    CHECK_NEAR(lamp[1], 0.21586f, 1e-5f);
    CHECK(lamp[2] == 0.0f);

    const std::vector<float> panel = typed({0.18f, 0.2f, 0.26f, 0.95f}, ColorOf::Screen);
    CHECK_NEAR(panel[0], 0.50196f, 1e-5f);
    CHECK_NEAR(panel[1], 0.50196f, 1e-5f);
    CHECK(panel[2] == 0.0f);
    CHECK(panel[3] == 0.95f);
}

TEST("a color dragged from a light's swatch to one of the UI's looks the same there, and to another light's it is the same") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float lamp[3]  = {2.0f, 1.6f, 1.12f};
    float spot[3]  = {0.0f, 0.0f, 0.0f};
    float panel[4] = {0.0f, 0.0f, 0.0f, 0.5f};
    Seen  from;
    Seen  light;
    Seen  screen;
    const auto draw = [&] {
        const auto field = [](const char* id, float* color, int channels, ColorOf of, Seen& swatch) {
            ImGui::SetNextItemWidth(240.0f);
            colorField(id, color, channels, of);
            swatch.look();
        };
        field("##lamp", lamp, 3, ColorOf::Light, from);
        field("##spot", spot, 3, ColorOf::Light, light);
        field("##panel", panel, 4, ColorOf::Screen, screen);
    };
    const auto dragTo = [&](const Seen& target) {
        pointer.moveTo({from.center().x, from.center().y});
        pointer.frame(draw);
        pointer.button(true);
        pointer.frame(draw);
        for (int i = 0; i < 2; ++i) {
            pointer.moveTo({target.center().x + static_cast<float>(i), target.center().y});
            pointer.frame(draw);
        }
        pointer.button(false);
        pointer.frame(draw);
    };
    pointer.frame(draw);
    dragTo(light);
    dragTo(screen);
    CHECK(std::equal(std::begin(spot), std::end(spot), std::begin(lamp)));
    CHECK(panel[0] == 1.0f);
    CHECK_NEAR(panel[1], 0.90633f, 1e-5f);
    CHECK_NEAR(panel[2], 0.77357f, 1e-5f);
    CHECK(panel[3] == 0.5f);
}

TEST("a sectioned picker lists its sections' items in their order, a search finds them in any, and Down then Enter picks the next found") {
    OpenPicker shapes(lightsAndShapes());
    // The first one listed is the hot one.
    CHECK(shapes.picker.shown == std::vector<int>{1, 0, 2});
    CHECK(shapes.picker.hot == 1);

    // The search has the keyboard as the picker opens.
    ImGui::GetIO().AddInputCharactersUTF8("c");
    shapes.frame();
    CHECK(shapes.picker.shown == std::vector<int>{0, 2});
    CHECK(shapes.picker.hot == 0);
    shapes.press(ImGuiKey_DownArrow);
    CHECK(shapes.picker.hot == 2);
    shapes.press(ImGuiKey_Enter);
    CHECK(shapes.chosen == "Cone");
    CHECK(!shapes.open);
}

TEST("a click on a sectioned picker's section lists its items alone, where Down then Enter picks the next one") {
    OpenPicker shapes(lightsAndShapes());
    const ImGuiWindow* rail = childWindow("##sections");
    REQUIRE(rail != nullptr);
    // The third row, after All and Lights.
    const float third = rail->Pos.y + EditorStyle::px(EditorStyle::LIST_ROW) * 2.5f;
    click(shapes.pointer, ImVec2(rail->Rect().GetCenter().x, third), [&] { shapes.draw(); });
    CHECK(shapes.picker.section == 1);
    CHECK(shapes.picker.shown == std::vector<int>{0, 2});
    CHECK(shapes.open);

    shapes.press(ImGuiKey_DownArrow);
    shapes.press(ImGuiKey_Enter);
    CHECK(shapes.chosen == "Cone");
}

TEST("a number field and a slider keep their number when \"nan\" or \"inf\" is typed") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float number = 7.0f;
    float share  = 0.5f;
    int   edits  = 0;
    Seen  field;
    Seen  bar;
    const auto draw = [&] {
        ImGui::SetNextItemWidth(200.0f);
        if (dragFloat(&number, {"##number", 0.0f, 0.0f, 0.1f, "%.2f"})) ++edits;
        field.look();
        ImGui::SetNextItemWidth(200.0f);
        if (sliderFloat(&share, {"##share", 0.0f, 1.0f, 0.0f, "%.2f"})) ++edits;
        bar.look();
    };
    const auto type = [&](const Seen& into, const char* text) {
        pointer.key(ImGuiMod_Ctrl, true);
        click(pointer, into.center(), draw);
        pointer.key(ImGuiMod_Ctrl, false);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        pointer.frame(draw);
        pointer.key(ImGuiKey_Enter, true);
        pointer.frame(draw);
        pointer.key(ImGuiKey_Enter, false);
        pointer.frame(draw);
    };
    pointer.frame(draw);

    type(field, "nan");
    type(field, "inf");
    type(bar, "nan");
    CHECK(number == 7.0f);
    CHECK(share == 0.5f);
    CHECK(edits == 0);

    type(field, "3");
    type(bar, "1");
    CHECK(number == 3.0f);
    CHECK(share == 1.0f);
    CHECK(edits == 2);
}

TEST("a list standing for values that differ carries a pick of the one it holds, and a box turns on at a click") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    const char* const kinds[] = {"Directional", "Point", "Spot"};
    int kind  = 1;
    int picks = 0;
    bool on = true;
    int flips = 0;
    Seen combo;
    Seen box;
    const auto draw = [&] {
        ImGui::SetNextItemWidth(200.0f);
        if (comboList("##kind", &kind, kinds, 3, 1u)) ++picks;
        combo.look();
        if (checkbox("##box", &on, 1u)) ++flips;
        box.look();
    };
    pointer.frame(draw);
    click(pointer, combo.center(), draw);
    ImGuiWindow* list = ImGui::FindWindowByName("##Combo_00");
    REQUIRE(list != nullptr);
    // The value it already holds.
    ImGui::ActivateItemByID(list->GetID("Point"));
    pointer.frame(draw);
    CHECK(picks == 1);
    CHECK(kind == 1);

    // The flag stays on and reports the click, so the other entities get it too.
    click(pointer, box.center(), draw);
    CHECK(on);
    CHECK(flips == 1);
}

TEST("a text standing for texts that differ is empty until typed into, and gives each what is typed at Enter alone") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    std::string text = "Play";
    int enters = 0;
    Seen field;
    const auto draw = [&] {
        if (editText(text, 1u)) ++enters;
        field.look();
    };
    pointer.frame(draw);
    click(pointer, field.center(), draw);
    ImGui::GetIO().AddInputCharactersUTF8("Go");
    pointer.frame(draw);
    CHECK(text == "Play");

    pointer.key(ImGuiKey_Enter, true);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, false);
    pointer.frame(draw);
    CHECK(text == "Go");
    CHECK(enters == 1);

    click(pointer, field.center(), draw);
    ImGui::GetIO().AddInputCharactersUTF8("Stop");
    pointer.frame(draw);
    pointer.key(ImGuiKey_Escape, true);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Escape, false);
    pointer.frame(draw);
    CHECK(text == "Go");
    CHECK(enters == 1);
}

TEST("a range's low end pulled past its high one stops at it, and does not move when the high one is the least") {
    Pointer pointer;
    const FieldInfo info{"span", nullptr, 0.0f, 10.0f};

    // Holds the low end's field, pulls it far to the right and lets go.
    const auto pullLow = [&](Math::FloatRange& range) {
        const auto frame = [&] {
            pointer.frame([&] { editRange(info, range, {}); });
        };
        // Wait past a double-click. In a window's first frames ImGui gives its first item the keyboard, and such a field is dragged by keys. A press soon after another types into the field.
        pointer.moveTo({40.0f, 20.0f});
        for (float waited = 0.0f; waited <= ImGui::GetIO().MouseDoubleClickTime; waited += ImGui::GetIO().DeltaTime) frame();
        pointer.button(true);
        frame();
        pointer.moveTo({640.0f, 20.0f});
        frame();
        frame();
        pointer.button(false);
        frame();
    };
    Math::FloatRange span{2.0f, 5.0f};
    pullLow(span);
    CHECK(span.min == 5.0f);
    CHECK(span.max == 5.0f);

    // The field's range is zero to zero, which ImGui reads as no bounds.
    Math::FloatRange none{0.0f, 0.0f};
    pullLow(none);
    CHECK(none.min == 0.0f);
    CHECK(none.max == 0.0f);
}
