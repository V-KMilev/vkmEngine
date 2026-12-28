#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include <algorithm>
#include <string>
#include <vector>

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include "core/input_map.h"
#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_choice.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_hint.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_key_binding.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_setting.h"
#include "ecs/component/ui/ui_shape.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/component/ui/ui_stack.h"
#include "ecs/component/ui/ui_tab.h"
#include "ecs/component/ui/ui_stats.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_text_field.h"
#include "ecs/component/ui/ui_toggle.h"
#include "ecs/scene.h"
#include "io/project/project.h"
#include "system/ui/ui_fonts.h"
#include "ui/style/editor_style.h"
#include "ui/widgets/cards.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/lists.h"

namespace Vkm::Engine {

namespace {

constexpr int BOX_LINES = 5;  ///< The most lines that a box shows at once. It scrolls to the rest.

void warnNoUIElement(const Scene& scene, EntityId id) {
    if (!scene.has<UIElement>(id)) cardNote(Note::Danger, "No UI Element to give it a rect: nothing draws.");
}

// A box as high as its lines, up to BOX_LINES. Values that differ keep the one line that shows the dash.
bool editLines(std::string& text, const FieldInfo&, MixedParts mixed) {
    if (mixed != 0) return editText(text, mixed);
    const auto  breaks = static_cast<int>(std::count(text.begin(), text.end(), '\n'));
    const float lines  = static_cast<float>(std::min(breaks + 1, BOX_LINES));
    const float height = ImGui::GetTextLineHeight() * lines + ImGui::GetStyle().FramePadding.y * 2.0f;
    return ImGui::InputTextMultiline("##v", &text, ImVec2(-1.0f, height));
}

void drawShapeRows(Rows<UIShape>& shape) {
    shape.row<&UIShape::cornerRadius>("%.1f");
    shape.row<&UIShape::borderWidth>("%.1f");
    if (shape.value().borderWidth > 0.0f) shape.row<&UIShape::borderColor>();
    shape.row<&UIShape::gradient>();
    if (shape.value().gradient) shape.row<&UIShape::bottomColor>();
}

} // namespace

std::vector<std::string> actionNames(const Project& project) {
    std::vector<std::string> names;
    for (const InputAction& action : project.actions) names.push_back(action.name);
    if (!isAmong(InputActions::UI_CLICK, names)) names.push_back(InputActions::UI_CLICK);
    return names;
}

CardInfo cardInfo(Tag<UICanvas>) {
    return {"UI Canvas", AddSection::UI, "A layer of UI drawn over the scene", EditorIcon::UICanvas};
}

void drawCard(Rows<UICanvas>& c, CardContext& card) {
    c.row<&UICanvas::referenceHeight>("%.0f");
    c.row<&UICanvas::referenceWidth>("%.0f");
    c.row<&UICanvas::sortOrder>();
    c.row<&UICanvas::pausesGame>();
    actionRow<&UICanvas::toggleAction>(c, card);
    actionRow<&UICanvas::backAction>(c, card);
}

CardInfo cardInfo(Tag<UIElement>) {
    return {"UI Element", AddSection::UI, "A rectangle placed on a canvas", EditorIcon::UIWidget};
}

void drawCard(Rows<UIElement>& c, CardContext& card) {
    c.row<&UIElement::anchor>("%.3f");
    c.row<&UIElement::pivot>("%.3f");
    c.row<&UIElement::position>("%.1f");
    c.row<&UIElement::size>("%.1f");
    c.row<&UIElement::relativeSize>("%.3f");
    c.row<&UIElement::fit>();
    c.slider<&UIElement::opacity>();
    if (!hasCanvasAncestor(card.scene(), card.id)) {
        cardNote(Note::Danger, "No UI Canvas above it: nothing draws. Drag it onto a canvas.");
    }
    c.more([&] {
        c.row<&UIElement::blocksPointer>();
        c.row<&UIElement::clipChildren>();
    });
}

CardInfo cardInfo(Tag<UIImage>) {
    return {"UI Image", AddSection::UI, "Fills its rectangle with a color or a picture", EditorIcon::UIImage};
}

void drawCard(Rows<UIImage>& c, CardContext& card) {
    c.row<&UIImage::color>();
    c.row<&UIImage::texture>();
    c.nested<&UIImage::shape>(drawShapeRows);
    warnNoUIElement(card.scene(), card.id);
}

CardInfo cardInfo(Tag<UIText>) {
    return {"UI Text", AddSection::UI, "Text in its rectangle", EditorIcon::UIText};
}

void drawCard(Rows<UIText>& c, CardContext& card) {
    const UIText& text = c.value();
    const std::vector<std::string>& fonts = card.ec.frame.project.fonts;
    c.rowWith<&UIText::text>(editLines);
    c.rowWith<&UIText::font>([&](std::string& name, const FieldInfo&, MixedParts mixed) {
        return nameCombo("##v", name, fonts, "The engine's", mixed);
    });
    c.row<&UIText::pixelSize>("%.0f");
    c.row<&UIText::align>();
    c.row<&UIText::valign>();
    c.row<&UIText::wrap>();
    c.row<&UIText::capitals>();
    c.row<&UIText::color>();
    c.row<&UIText::shadow>(nullptr, Shown::Color);
    warnNoUIElement(card.scene(), card.id);
    if (!text.font.empty() && !isAmong(text.font, fonts)) {
        cardNote(Note::Danger, "None of the project's fonts: the game draws nothing.");
    } else if (!uiFont(card.resources(), text.font)) {
        const char* font = text.font.empty() ? "the engine's" : text.font.c_str();
        cardNote(Note::Danger, "Its font, %s, is not loaded: nothing draws.", font);
    }
}

CardInfo cardInfo(Tag<UIButton>) {
    return {"UI Button", AddSection::UI, "Clicked, it sends an event", EditorIcon::UIButton};
}

void drawCard(Rows<UIButton>& c, CardContext& card) {
    c.row<&UIButton::interactable>();
    c.row<&UIButton::normalColor>();
    c.row<&UIButton::hoverColor>();
    c.row<&UIButton::pressedColor>();
    c.row<&UIButton::disabledColor>();
    c.nested<&UIButton::shape>(drawShapeRows);
    warnNoUIElement(card.scene(), card.id);
}

CardInfo cardInfo(Tag<UIScroll>) {
    return {"UI Scroll", AddSection::UI, "Scrolls what lies under it", EditorIcon::UIScroll};
}

void drawCard(Rows<UIScroll>& c, CardContext& card) {
    const UIScroll& s = c.value();
    c.row<&UIScroll::offset>("%.0f");
    c.row<&UIScroll::wheelStep>("%.0f");
    warnNoUIElement(card.scene(), card.id);
    const glm::vec2 room = s.range();
    const glm::vec2 full = s.contentSize;
    const glm::vec2 seen = s.viewSize;
    ImGui::TextDisabled("Content %.0f x %.0f, view %.0f x %.0f", full.x, full.y, seen.x, seen.y);
    if (room.x <= 0.0f && room.y <= 0.0f) cardNote(Note::Info, "The content fits: nothing to scroll.");
}

CardInfo cardInfo(Tag<UIStack>) {
    return {"UI Stack", AddSection::UI, "Lays its children out in a column or a row", EditorIcon::Levels};
}

void drawCard(Rows<UIStack>& c, CardContext& card) {
    c.row<&UIStack::axis>();
    c.row<&UIStack::spacing>("%.0f");
    warnNoUIElement(card.scene(), card.id);
}

CardInfo cardInfo(Tag<UISlider>) {
    return {"UI Slider", AddSection::UI, "A value dragged along a track", EditorIcon::UISlider};
}

void drawCard(Rows<UISlider>& c, CardContext& card) {
    const UISlider& s = c.value();
    // The range is the slider's own Min and Max.
    c.rowWith<&UISlider::value>([&](float& value, const FieldInfo& info, MixedParts mixed) {
        FieldInfo bounded = info;
        bounded.min = s.minValue;
        bounded.max = s.maxValue;
        return editFloat(bounded, value, {"%.3f", Shown::Plain, mixed});
    });
    c.row<&UISlider::minValue>("%.3f");
    c.row<&UISlider::maxValue>("%.3f");
    c.row<&UISlider::step>("%.3f");
    c.row<&UISlider::fill>();
    c.row<&UISlider::knob>();
    warnNoUIElement(card.scene(), card.id);
    if (!card.scene().has<UIButton>(card.id)) cardNote(Note::Danger, "No UI Button: nothing to drag.");
    if (!(s.maxValue > s.minValue)) cardNote(Note::Danger, "Max is not above Min: it cannot move.");
}

CardInfo cardInfo(Tag<UIToggle>) {
    return {"UI Toggle", AddSection::UI, "On or off", EditorIcon::UIToggle};
}

void drawCard(Rows<UIToggle>& c, CardContext& card) {
    c.row<&UIToggle::on>();
    c.row<&UIToggle::onColor>();
    c.row<&UIToggle::knob>();
    warnNoUIElement(card.scene(), card.id);
    if (!card.scene().has<UIButton>(card.id)) cardNote(Note::Danger, "No UI Button: nothing to click.");
}

CardInfo cardInfo(Tag<UITab>) {
    return {"UI Tab", AddSection::UI, "Shows its page, hiding the pages of the tabs beside it", EditorIcon::UIToggle};
}

void drawCard(Rows<UITab>& c, CardContext& card) {
    c.row<&UITab::page>();
    c.row<&UITab::onColor>();
    warnNoUIElement(card.scene(), card.id);
    if (!card.scene().has<UIButton>(card.id)) cardNote(Note::Danger, "No UI Button: nothing to click.");
    if (!card.scene().has<UIElement>(c.value().page)) cardNote(Note::Danger, "Its page has no UI Element: nothing shows.");
}

CardInfo cardInfo(Tag<UIChoice>) {
    return {"UI Choice", AddSection::UI, "One of a list, stepped with arrows", EditorIcon::UIChoice};
}

void drawCard(Rows<UIChoice>& c, CardContext& card) {
    UIChoice& choice = c.value();
    // One option on each line.
    c.rowWith<&UIChoice::options>([&](std::vector<std::string>& options, const FieldInfo&, MixedParts) {
        std::string lines;
        for (size_t i = 0; i < options.size(); ++i) lines += (i > 0 ? "\n" : "") + options[i];
        const ImVec2 box(-1.0f, ImGui::GetTextLineHeightWithSpacing() * BOX_LINES);
        if (!ImGui::InputTextMultiline("##v", &lines, box)) return false;
        lines.erase(std::remove(lines.begin(), lines.end(), '\r'), lines.end());
        options.clear();
        size_t start = 0;
        for (size_t end; (end = lines.find('\n', start)) != std::string::npos; start = end + 1) {
            options.push_back(lines.substr(start, end - start));
        }
        if (!lines.empty()) options.push_back(lines.substr(start));
        return true;
    });
    const int last = std::max(static_cast<int>(choice.options.size()) - 1, 0);
    const auto steps = [&](int& index, const FieldInfo&, MixedParts mixed) {
        return sliderInt(&index, {"##v", 0, last}, mixed);
    };
    c.rowWith<&UIChoice::index>(steps);
    c.row<&UIChoice::back>();
    c.row<&UIChoice::next>();
    c.row<&UIChoice::text>();

    warnNoUIElement(card.scene(), card.id);
    const bool back = card.scene().has<UIButton>(choice.back);
    const bool next = card.scene().has<UIButton>(choice.next);
    if (!back && !next) cardNote(Note::Danger, "Back and Next are no UI Buttons: nothing steps it.");
    else if (!back)     cardNote(Note::Danger, "Back is no UI Button: that arrow does nothing.");
    else if (!next)     cardNote(Note::Danger, "Next is no UI Button: that arrow does nothing.");
    if (choice.index < 0 || choice.index >= static_cast<int>(choice.options.size())) {
        cardNote(Note::Warning, "Index names no option: it shows nothing.");
    }
}

CardInfo cardInfo(Tag<UISetting>) {
    return {"UI Setting", AddSection::UI, "Shows and sets one of the player's choices", EditorIcon::Gamepad};
}

void drawCard(Rows<UISetting>& c, CardContext& card) {
    c.row<&UISetting::choice>();
    c.row<&UISetting::readout>();
    const UISetting& setting = c.value();
    const Project& project = card.ec.frame.project;
    const bool volume = setting.choice == UISetting::Choice::Volume;
    if (volume || setting.choice == UISetting::Choice::Game) {
        std::vector<std::string> names = project.soundBuses;
        if (!volume) {
            names.clear();
            for (const NamedValue& listed : project.choices) names.push_back(listed.name);
        }
        c.rowWith<&UISetting::name>([&](std::string& name, const FieldInfo&, MixedParts mixed) {
            return nameCombo("##v", name, names, volume ? "Master" : "None", mixed);
        });
        const bool master = volume && setting.name.empty();
        if (!master && !isAmong(setting.name, names)) {
            cardNote(Note::Warning, "None of the project's %s: the control sets nothing.", volume ? "sound buses" : "choices");
        }
    }
    const Scene& scene   = card.scene();
    const bool   control = scene.has<UISlider>(card.id) || scene.has<UIToggle>(card.id);
    if (!control && !scene.has<UIChoice>(card.id)) {
        cardNote(Note::Danger, "No UI Slider, UI Toggle or UI Choice: nothing shows the choice.");
    }
}

CardInfo cardInfo(Tag<UIKeyBinding>) {
    return {"UI Key Binding", AddSection::UI, "An action's key, rebound by a click", EditorIcon::Keyboard};
}

void drawCard(Rows<UIKeyBinding>& c, CardContext& card) {
    actionRow<&UIKeyBinding::action>(c, card);
    c.row<&UIKeyBinding::scale>("%.1f");
    c.row<&UIKeyBinding::prompt>();
    if (!card.scene().has<UIButton>(card.id)) cardNote(Note::Danger, "No UI Button: nothing to click.");
    if (!card.scene().has<UIText>(card.id))   cardNote(Note::Danger, "No UI Text: the key shows nowhere.");
}

CardInfo cardInfo(Tag<UIStats>) {
    const char* hint = "How the game runs, such as the frame rate and the ping, while the player shows them";
    return {"UI Stats", AddSection::UI, hint, EditorIcon::Info};
}

void drawCard(Rows<UIStats>& c, CardContext& card) {
    using Read  = UIStats::Read;
    using Names = Reflect::EnumNames<Read>;
    // A pick for each read in its order, a cross that takes it out, and a button that adds the first read the list lacks.
    c.rowWith<&UIStats::reads>([](std::vector<Read>& reads, const FieldInfo&, MixedParts mixed) {
        bool changed = false;
        // A group, so that each pick starts in the value column.
        ImGui::BeginGroup();
        const bool removed = drawEntries(reads, [&](size_t i) {
            int picked = static_cast<int>(reads[i]);
            ImGui::SetNextItemWidth(-removeRoom());
            if (enumList("##read", &picked, Names::values, static_cast<int>(Names::count), mixed)) {
                reads[i] = static_cast<Read>(picked);
                changed  = true;
            }
            return removeButton("remove", "Take this read out");
        });
        const auto listed = [&](size_t read) {
            return std::find(reads.begin(), reads.end(), static_cast<Read>(read)) != reads.end();
        };
        size_t lacked = 0;
        while (lacked < Names::count && listed(lacked)) ++lacked;
        ImGui::BeginDisabled(lacked == Names::count);
        if (ImGui::Button("+  Add Read", ImVec2(-1.0f, 0.0f))) {
            reads.push_back(static_cast<Read>(lacked));
            changed = true;
        }
        ImGui::EndDisabled();
        ImGui::EndGroup();
        return changed || removed;
    });
    c.row<&UIStats::stacked>();
    if (c.value().reads.empty()) cardNote(Note::Warning, "No reads: the text stays empty.");
    if (!card.scene().has<UIText>(card.id)) cardNote(Note::Danger, "No UI Text: the stats show nowhere.");
}

CardInfo cardInfo(Tag<UIHint>) {
    return {"UI Hint", AddSection::UI, "Words about its element, shown while the pointer is over it", EditorIcon::Info};
}

void drawCard(Rows<UIHint>& c, CardContext& card) {
    c.row<&UIHint::text>();
    c.row<&UIHint::line>();
    const Scene& scene = card.scene();
    if (!scene.has<UIImage>(card.id) && !scene.has<UIButton>(card.id)) {
        cardNote(Note::Danger, "No UI Image or UI Button: the pointer is never over it.");
    }
    if (!scene.has<UIText>(c.value().line)) cardNote(Note::Danger, "Its line has no UI Text: the words show nowhere.");
}

CardInfo cardInfo(Tag<UITextField>) {
    return {"UI Text Field", AddSection::UI, "Text the player types, sent with Enter", EditorIcon::UIText};
}

void drawCard(Rows<UITextField>& c, CardContext& card) {
    c.row<&UITextField::caret>();
    c.row<&UITextField::maxLength>();
    if (!card.scene().has<UIButton>(card.id)) cardNote(Note::Danger, "No UI Button: nothing to click.");
    if (!card.scene().has<UIText>(card.id))   cardNote(Note::Danger, "No UI Text: nothing typed shows.");
}

VKM_COMPONENT_CARD(UICanvas)
VKM_COMPONENT_CARD(UIElement)
VKM_COMPONENT_CARD(UIImage)
VKM_COMPONENT_CARD(UIText)
VKM_COMPONENT_CARD(UIButton)
VKM_COMPONENT_CARD(UIScroll)
VKM_COMPONENT_CARD(UIStack)
VKM_COMPONENT_CARD(UISlider)
VKM_COMPONENT_CARD(UIToggle)
VKM_COMPONENT_CARD(UITab)
VKM_COMPONENT_CARD(UIChoice)
VKM_COMPONENT_CARD(UISetting)
VKM_COMPONENT_CARD(UIKeyBinding)
VKM_COMPONENT_CARD(UIStats)
VKM_COMPONENT_CARD(UIHint)
VKM_COMPONENT_CARD(UITextField)

} // namespace Vkm::Engine
