// The editor's controls, where a control has a behavior to test.

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "ecs/component/prefab/prefab_instance.h"
#include "ecs/scene.h"
#include "ui/style/editor_style.h"
#include "ui/value_widgets.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"
#include "ui/widgets/text_lines.h"

#include "editor/desk.h"
#include "harness/check.h"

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
    float  width() const { return max.x - min.x; }
    float  height() const { return max.y - min.y; }
    ImVec2 center() const { return ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f); }
};

size_t occurrences(const std::string& text, const std::string& part) {
    size_t count = 0;
    size_t at    = text.find(part);
    while (at != std::string::npos) {
        ++count;
        at = text.find(part, at + part.size());
    }
    return count;
}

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

TEST("a color's edit gives a selection what was edited: a hex code its red, green and blue, and a number typed in the picker that one alone") {
    struct Edit {
        float    panel[4] = {0.18f, 0.2f, 0.26f, 0.95f};
        uint32_t given    = 0;
    };
    const auto typed = [](const auto& fieldIn, const char* text) {
        Pointer pointer;
        applyEditorTheme(1.0f);
        Edit edit;
        Seen swatch;
        const auto draw = [&] {
            ImGui::SetNextItemWidth(240.0f);
            // The colors of the selection differ in every channel.
            edit.given |= colorField("##color", edit.panel, 4, ColorOf::Screen, 0b1111u).bits;
            swatch.look();
        };
        pointer.frame(draw);
        click(pointer, swatch.center(), draw);
        pointer.frame(draw);

        ImGuiContext& g = *ImGui::GetCurrentContext();
        CHECK(g.OpenPopupStack.Size == 1);
        if (g.OpenPopupStack.Size != 1) return edit;
        ImGui::ActivateItemByID(fieldIn(*g.OpenPopupStack[0].Window));
        g.NavNextActivateFlags = ImGuiActivateFlags_PreferInput;
        pointer.frame(draw);
        CHECK(edit.given == 0u);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        pointer.frame(draw);
        for (const bool down : {true, false}) {
            pointer.key(ImGuiKey_Enter, down);
            pointer.frame(draw);
        }
        return edit;
    };
    const auto hex    = [](ImGuiWindow& picker) { return picker.GetID("##hex"); };
    const auto number = [](int channel) {
        return [channel](ImGuiWindow& picker) { return ImHashStr("##v", 0, picker.GetID(channel)); };
    };

    CHECK(typed(hex, "#808000").given == 0b0111u);
    const Edit clear = typed(number(3), "0.5");
    CHECK(clear.given == 0b1000u);
    CHECK(clear.panel[3] == 0.5f);
    CHECK(typed(number(0), "0.75").given == 0b0001u);
    // The number that it has already lines the others up with it.
    CHECK(typed(number(3), "0.95").given == 0b1000u);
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

TEST("a long list opens sixteen rows tall under its search, and says so when the search finds nothing") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    std::vector<ComboRow> rows;
    for (int i = 0; i < 40; ++i) rows.push_back({"row " + std::to_string(i)});
    float row = 0.0f;
    Seen  combo;
    const auto draw = [&] {
        row = ImGui::GetTextLineHeightWithSpacing();
        ImGui::SetNextItemWidth(200.0f);
        searchCombo("##rows", "row 0", [&] { return rows; });
        combo.look();
    };
    pointer.frame(draw);
    click(pointer, combo.center(), draw);
    for (int i = 0; i < 3; ++i) pointer.frame(draw);

    const ImGuiWindow* list = ImGui::FindWindowByName("##Combo_00");
    CHECK(list != nullptr);
    if (!list) return;
    CHECK(list->Active);
    CHECK(list->Size.y >= 16.0f * row);
    CHECK(list->Size.y < 18.0f * row + ImGui::GetStyle().WindowPadding.y * 2.0f + 2.0f * row);

    std::string said;
    ImGui::GetIO().AddInputCharactersUTF8("no such row");
    pointer.frame([&] {
        ImGui::LogToBuffer();
        draw();
        said = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    CHECK(said.find("Nothing matches the search.") != std::string::npos);
}

TEST("Escape empties a long list's search, and the next one closes the list") {
    Pointer pointer;
    applyEditorTheme(1.0f);
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    std::vector<ComboRow> rows;
    for (int i = 0; i < 40; ++i) rows.push_back({"row " + std::to_string(i)});
    Seen combo;
    const auto draw = [&] {
        searchCombo("##rows", "row 0", [&] { return rows; });
        combo.look();
    };
    const auto openAfterEscape = [&] {
        for (const bool down : {true, false}) {
            pointer.key(ImGuiKey_Escape, down);
            pointer.frame(draw);
        }
        return ImGui::FindWindowByName("##Combo_00")->Active;
    };
    pointer.frame(draw);
    click(pointer, combo.center(), draw);
    // The search has the keyboard a frame after the list opens.
    pointer.frame(draw);
    ImGui::GetIO().AddInputCharactersUTF8("row 3");
    pointer.frame(draw);
    REQUIRE(ImGui::FindWindowByName("##Combo_00") != nullptr);

    CHECK(openAfterEscape());
    CHECK(!openAfterEscape());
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

TEST("a sectioned picker's recent items go on over a second line when their names are too long for one") {
    SectionedPicker offer;
    offer.sections = {"Lights"};
    offer.items    = {
        {"Directional Light", EditorIcon::LightDir, 0, 0, {}},
        {"Reflection Probe", EditorIcon::Probe, 0, 0, {}},
        {"Irradiance Volume", EditorIcon::Volume, 0, 0, {}}
    };
    offer.recent = {0, 1, 2};
    OpenPicker lights(std::move(offer));
    const ImGuiWindow* list = childWindow("##items");
    REQUIRE(list != nullptr);
    CHECK(list->ContentSize.x > 0.0f);
    CHECK(list->ContentSize.x <= list->WorkRect.GetWidth());
}

TEST("a number, a vector's axis, a slider and a color standing for values that differ show a dash in place of theirs, until held") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float number  = 7.25f;
    float share   = 0.25f;
    float axes[3] = {1.5f, 2.5f, 3.5f};
    float lamp[3] = {1.0f, 0.8f, 0.56f};
    Seen  field;
    std::string shown;
    const auto draw = [&] {
        ImGui::LogToBuffer();
        ImGui::SetNextItemWidth(200.0f);
        dragFloat(&number, {"##number", 0.0f, 0.0f, 0.1f, "%.2f"}, 1u);
        field.look();
        ImGui::SetNextItemWidth(200.0f);
        sliderFloat(&share, {"##share", 0.0f, 1.0f, 0.0f, "%.2f"}, 1u);
        vec3Fields(axes, {"##v", 0.0f, 0.0f, 0.1f, "%.2f"}, 0b010u);
        ImGui::SetNextItemWidth(240.0f);
        colorField("##lamp", lamp, 3, ColorOf::Light, 1u);
        shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    };
    pointer.frame(draw);
    // ImGui logs a field's own text too, which it draws transparent under the editor's, so a value the editor shows is in the log twice.
    CHECK(occurrences(shown, MIXED_DASH) == 4);
    CHECK(occurrences(shown, "7.25") == 1);
    CHECK(occurrences(shown, "0.25") == 1);
    CHECK(occurrences(shown, "2.50") == 1);
    CHECK(occurrences(shown, "1.50") == 2);
    CHECK(occurrences(shown, "3.50") == 2);
    CHECK(shown.find('#') == std::string::npos);

    // While it is held, the number shows the value it is dragged from.
    pointer.moveTo({field.center().x, field.center().y});
    pointer.frame(draw);
    pointer.button(true);
    pointer.frame(draw);
    pointer.frame(draw);
    CHECK(occurrences(shown, "7.25") == 2);
    CHECK(occurrences(shown, MIXED_DASH) == 3);
    pointer.button(false);
    pointer.frame(draw);
}

TEST("a number that rounds to zero shows no minus, whatever is written round it, and is kept as it is") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float number  = -0.004f;
    float share   = -0.0f;
    float axes[3] = {-0.0f, -0.0051f, 0.0f};
    std::string shown;
    pointer.frame([&] {
        ImGui::LogToBuffer();
        dragFloat(&number, {"##number", 0.0f, 0.0f, 0.1f, "at %.2f m/s2"});
        sliderFloat(&share, {"##share", -1.0f, 1.0f, 0.0f, "%+.1f EV"});
        vec3Fields(axes, {"##v", 0.0f, 0.0f, 0.1f, "%.2f"});
        shown = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    // Each is in the log twice: as ImGui writes it, drawn transparent, and as the editor shows it.
    CHECK(occurrences(shown, "at -0.00 m/s2") == 1);
    CHECK(occurrences(shown, "at 0.00 m/s2") == 1);
    CHECK(occurrences(shown, "-0.0 EV") == 1);
    CHECK(occurrences(shown, "+0.0 EV") == 1);
    CHECK(occurrences(shown, "-0.00") == 2);
    CHECK(occurrences(shown, "-0.01") == 2);
    CHECK(number == -0.004f);
    CHECK(std::signbit(axes[0]));
}

TEST("a number standing for values that differ, typed in as it stands and given by Enter, is an edit, and let go of by Escape none") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float number = 7.0f;
    int   edits  = 0;
    Seen  field;
    const auto draw = [&] {
        ImGui::SetNextItemWidth(200.0f);
        if (dragFloat(&number, {"##number", 0.0f, 0.0f, 0.1f, "%.2f"}, 1u)) ++edits;
        field.look();
    };
    pointer.frame(draw);
    // "7" over its own "7.00", which is the same number.
    click(pointer, field.center(), draw);
    click(pointer, field.center(), draw);
    ImGui::GetIO().AddInputCharactersUTF8("7");
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, true);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Enter, false);
    pointer.frame(draw);
    CHECK(number == 7.0f);
    CHECK(edits == 1);

    click(pointer, field.center(), draw);
    click(pointer, field.center(), draw);
    ImGui::GetIO().AddInputCharactersUTF8("5");
    pointer.frame(draw);
    pointer.key(ImGuiKey_Escape, true);
    pointer.frame(draw);
    pointer.key(ImGuiKey_Escape, false);
    pointer.frame(draw);
    CHECK(number == 7.0f);
    CHECK(edits == 1);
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

TEST("a row's tooltip takes the place of its widget's own, but not of one a part of the widget gives, as a key row's cross") {
    Pointer pointer;
    Seen    whole;
    Seen    cross;
    const auto draw = [&] {
        ImGui::Button("whole");
        ImGui::SetItemTooltip("The widget's own");
        whole.look();
        rowTooltip("The row's tip", false);

        // A curve's rows: a group whose key row has a remove cross.
        ImGui::BeginGroup();
        ImGui::TextUnformatted("plot");
        removeButton("remove", "Remove this key");
        cross.look();
        ImGui::EndGroup();
        rowTooltip("The curve row's tip", false);
    };
    pointer.frame(draw);
    // A few long frames without movement last longer than the tooltip's delay.
    ImGui::GetIO().DeltaTime = 0.25f;
    const auto restOn = [&](const Seen& item) {
        pointer.moveTo({item.center().x, item.center().y});
        std::string text;
        for (int rest = 0; rest < 4; ++rest) {
            pointer.frame([&] {
                ImGui::LogToBuffer();
                draw();
                text = ImGui::GetCurrentContext()->LogBuffer.c_str();
                ImGui::LogFinish();
            });
        }
        return text;
    };

    // The log also holds the widget's own tooltip, which is built before the row's hides it.
    CHECK(occurrences(restOn(whole), "The row's tip") == 1);

    const std::string overCross = restOn(cross);
    CHECK(occurrences(overCross, "Remove this key") == 1);
    CHECK(occurrences(overCross, "The curve row's tip") == 0);
}

TEST("a sentence too long for its line is cut at its end, and no letter of its start is lost") {
    Pointer pointer;
    pointer.frame([&] {
        const std::string sentence = "A square of lamps to light before the night ends";
        const float whole = ImGui::CalcTextSize(sentence.c_str()).x;
        CHECK(sentenceLine(sentence, whole) == sentence);
        const std::string cut = sentenceLine(sentence, whole * 0.5f);
        REQUIRE(cut.size() > 3);
        CHECK(cut.compare(cut.size() - 3, 3, "...") == 0);
        CHECK(sentence.compare(0, cut.size() - 3, cut, 0, cut.size() - 3) == 0);
        CHECK(ImGui::CalcTextSize(cut.c_str()).x <= whole * 0.5f);
    });
}

TEST("a fact too long for its row is cut in its middle, and its tooltip shows it whole") {
    Pointer pointer;
    ImGui::GetIO().DisplaySize.x = 240.0f;
    const std::string rig = "assets/character/mannequin.glb:skeleton";
    Seen  fact;
    float edge = 0.0f;
    const auto words = [&] {
        std::string text;
        pointer.frame([&] {
            edge = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            ImGui::LogToBuffer();
            factRow("Rig", rig.c_str());
            fact.look();
            text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return text;
    };
    CHECK(countIn(words(), rig) == 0);
    CHECK(fact.max.x <= edge);
    // A few long frames without movement last longer than the tooltip's delay.
    ImGui::GetIO().DeltaTime = 0.25f;
    pointer.moveTo({fact.center().x, fact.center().y});
    for (int rest = 0; rest < 3; ++rest) words();
    CHECK(countIn(words(), rig) == 1);
}

TEST("an entity's field inside a prefab instance says why it is off in its tooltip, and nothing under it") {
    Pointer pointer;
    Scene scene;
    const EntityId root = scene.createEntity();
    scene.add(root, PrefabInstance{"prefabs/door.json", {}});
    EntityId target;
    Seen field;
    const auto draw = [&] {
        pickEntity(scene, root, target);
        rowTooltip("The row's tip", false);
        field.look();
    };
    const auto words = [&] {
        std::string text;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            draw();
            text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return text;
    };
    const char* why = "an override cannot name an entity";
    words();
    CHECK(occurrences(words(), why) == 0);
    // A few long frames without movement last longer than the tooltip's delay.
    ImGui::GetIO().DeltaTime = 0.25f;
    pointer.moveTo({field.center().x, field.center().y});
    for (int rest = 0; rest < 3; ++rest) words();
    const std::string rested = words();
    CHECK(occurrences(rested, why) == 1);
    CHECK(occurrences(rested, "The row's tip") == 0);
}

TEST("a track slider takes the value under the pointer, kept inside its ends") {
    Pointer pointer;
    float size = 75.0f;
    Seen  track;
    const auto draw = [&] {
        trackSlider("##size", &size, 50.0f, 150.0f, 200.0f);
        track.look();
    };
    pointer.frame(draw);
    REQUIRE(track.width() == 200.0f);

    click(pointer, track.center(), draw);
    CHECK_NEAR(size, 100.0f, 0.01f);
    click(pointer, ImVec2(track.max.x - 1.0f, track.center().y), draw);
    CHECK(size == 150.0f);
    click(pointer, ImVec2(track.min.x + 1.0f, track.center().y), draw);
    CHECK(size == 50.0f);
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
