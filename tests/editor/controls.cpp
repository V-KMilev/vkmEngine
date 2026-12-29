// The editor's controls, where a control has a behavior to test.

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "ecs/scene.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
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

// A sectioned picker in an open popup under its button, with the keyboard navigation on, as in the editor.
struct OpenPicker {
    Pointer         pointer;
    Seen            button;
    SectionedPicker offer;
    SectionedPicker picker;
    std::string     chosen;
    bool            open = false;

    explicit OpenPicker(SectionedPicker offered) : offer(std::move(offered)) {
        applyEditorTheme(1.0f);
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        frame();
        click(pointer, button.center(), [&] { draw(); });
        frame();
    }

    void draw() {
        if (ImGui::Button("+")) ImGui::OpenPopup("##picker");
        button.look();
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

TEST("closed cards stand 40 pixels apart, and a card's header stays where it is when the card opens") {
    Pointer pointer;
    applyEditorTheme(1.0f);
    const char* titles[] = {"First", "Second", "Third"};
    Seen heads[3];
    const auto draw = [&] {
        for (int i = 0; i < 3; ++i) {
            const bool open = beginComponentCard(titles[i], EditorIcon::None, false);
            heads[i].look();
            if (open) ImGui::TextUnformatted("a row");
            endComponentCard();
        }
    };
    pointer.frame(draw);
    CHECK(heads[1].min.y - heads[0].min.y == 40.0f);
    CHECK(heads[2].min.y - heads[1].min.y == 40.0f);

    const float second = heads[1].min.y;
    click(pointer, heads[1].center(), draw);
    CHECK(heads[1].min.y == second);
    CHECK(heads[2].min.y - heads[1].min.y > 56.0f);
}

TEST("a color's hex code is the color on the screen, for a light and for the UI, shown and typed") {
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
    const auto shown = [](std::vector<float> color, ColorOf of) {
        Pointer pointer;
        applyEditorTheme(1.0f);
        std::string text;
        pointer.frame([&] {
            ImGui::LogToBuffer();
            ImGui::SetNextItemWidth(240.0f);
            colorField("##color", color.data(), static_cast<int>(color.size()), of);
            text = ImGui::GetCurrentContext()->LogBuffer.c_str();
            ImGui::LogFinish();
        });
        return text;
    };
    const std::vector<float> lamp = typed({0.9f, 0.7f, 0.3f}, ColorOf::Light);
    CHECK_NEAR(lamp[0], 0.21586f, 1e-5f);
    CHECK_NEAR(lamp[1], 0.21586f, 1e-5f);
    CHECK(lamp[2] == 0.0f);
    CHECK(countIn(shown(lamp, ColorOf::Light), "#808000") == 1);
    // Past 1 there is no hex code, though a red of 4 could be clipped.
    CHECK(countIn(shown({4.0f, 1.0f, 0.5f}, ColorOf::Light), "#") == 0);

    const std::vector<float> panel = typed({0.18f, 0.2f, 0.26f, 0.95f}, ColorOf::Screen);
    CHECK_NEAR(panel[0], 0.50196f, 1e-5f);
    CHECK_NEAR(panel[1], 0.50196f, 1e-5f);
    CHECK(panel[2] == 0.0f);
    CHECK(panel[3] == 0.95f);
    CHECK(countIn(shown(panel, ColorOf::Screen), "#808000") == 1);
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

TEST("a sectioned picker lists its items by section or by a search in all, and the arrows and Enter pick one") {
    OpenPicker shapes(lightsAndShapes());
    // The first one listed is the hot one.
    CHECK(shapes.picker.shown == std::vector<int>{1, 0, 2});
    CHECK(shapes.picker.hot == 1);

    // The search has the keyboard as the picker opens, and looks in every section.
    ImGui::GetIO().AddInputCharactersUTF8("n");
    shapes.frame();
    CHECK(shapes.picker.shown == std::vector<int>{1, 2});
    CHECK(shapes.picker.hot == 1);
    shapes.press(ImGuiKey_DownArrow);
    CHECK(shapes.picker.hot == 2);

    const ImGuiWindow* rail = childWindow("##sections");
    REQUIRE(rail != nullptr);
    // The third row, after All and Lights.
    const float third = rail->Pos.y + EditorStyle::px(EditorStyle::LIST_ROW) * 2.5f;
    click(shapes.pointer, ImVec2(rail->Rect().GetCenter().x, third), [&] { shapes.draw(); });
    CHECK(shapes.picker.shown == std::vector<int>{0, 2});
    CHECK(shapes.picker.hot == 0);
    CHECK(shapes.open);

    shapes.press(ImGuiKey_DownArrow);
    shapes.press(ImGuiKey_Enter);
    CHECK(shapes.chosen == "Cone");
    CHECK(!shapes.open);
}

TEST("the Enter that opens a sectioned picker from its button picks nothing in it, however long it is held") {
    OpenPicker shapes(lightsAndShapes());
    // The button has the keyboard again once the picker closes.
    shapes.press(ImGuiKey_Enter);
    REQUIRE(!shapes.open);
    shapes.chosen.clear();

    shapes.pointer.key(ImGuiKey_Enter, true);
    for (int frame = 0; frame < 60; ++frame) shapes.frame();
    shapes.pointer.key(ImGuiKey_Enter, false);
    shapes.frame();
    CHECK(shapes.open);
    CHECK(shapes.chosen.empty());

    shapes.press(ImGuiKey_Enter);
    CHECK(shapes.chosen == "Sun");
    CHECK(!shapes.open);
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

TEST("a number from 0 to 1 is set by a click along its bar, and one of any other range is not") {
    Pointer pointer;
    applyEditorTheme(1.0f);

    float share = 0.5f;
    float count = 5.0f;
    Seen  bar;
    Seen  field;
    const auto draw = [&] {
        ImGui::SetNextItemWidth(200.0f);
        ImGui::PushID("share");
        editWidget(FieldInfo{"share", nullptr, 0.0f, 1.0f}, share, RowLook{}, nullptr);
        ImGui::PopID();
        bar.look();
        ImGui::SetNextItemWidth(200.0f);
        ImGui::PushID("count");
        editWidget(FieldInfo{"count", nullptr, 0.0f, 10.0f}, count, RowLook{}, nullptr);
        ImGui::PopID();
        field.look();
    };
    pointer.frame(draw);
    click(pointer, {ImLerp(bar.min.x, bar.max.x, 0.25f), bar.center().y}, draw);
    click(pointer, {ImLerp(field.min.x, field.max.x, 0.25f), field.center().y}, draw);
    CHECK_NEAR(share, 0.25f, 0.05f);
    CHECK(count == 5.0f);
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

TEST("a long tip stands on several lines") {
    Pointer pointer;
    applyEditorTheme(1.0f);
    const auto tipSize = [&](const std::string& words) {
        Seen button;
        const auto draw = [&] {
            ImGui::Button("Reset");
            button.look();
            itemTip("%s", words.c_str());
        };
        pointer.frame(draw);
        // A few long frames without movement last longer than the tooltip's delay.
        ImGui::GetIO().DeltaTime = 0.25f;
        pointer.moveTo({button.center().x, button.center().y});
        for (int rest = 0; rest < 4; ++rest) pointer.frame(draw);
        const ImGuiWindow* tip = childWindow("##Tooltip");
        REQUIRE(tip);
        return tip->Size;
    };
    const std::string words = "Puts every value of the card back to its default. ";
    const ImVec2 once      = tipSize(words);
    const ImVec2 fourTimes = tipSize(words + words + words + words);
    CHECK(fourTimes.x < once.x * 2.0f);
    CHECK(fourTimes.y > once.y * 1.5f);
}
