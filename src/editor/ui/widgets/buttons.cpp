#include "ui/widgets/buttons.h"

#include <algorithm>

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"

namespace Vkm::Engine {

namespace {

constexpr float BUTTON_WIDTH = 96.0f;  ///< The least width of an actionButton, in design pixels.

constexpr float SEGMENT_INSET = 2.0f;  ///< From a chosen segment's fill to the control's edge, in design pixels.

// Shares of a toggleChip's color while it is on.
constexpr float CHIP_EDGE    = 0.55f;
constexpr float CHIP_FILL    = 0.22f;
constexpr float CHIP_HOVERED = 0.30f;
constexpr float CHIP_HELD    = 0.38f;

} // namespace

float buttonWidth(const char* label) {
    const float words = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 4.0f;
    return std::max(EditorStyle::px(BUTTON_WIDTH), words);
}

bool actionButton(const char* label, ButtonRole role, float width) {
    const bool    destroys = role == ButtonRole::Destroy;
    const ImVec4& tone     = destroys ? EditorStyle::DANGER : EditorStyle::ACCENT;
    const ImVec4& hover    = destroys ? EditorStyle::DANGER_HOV : EditorStyle::ACCENT_HOV;
    if (role != ButtonRole::Plain) EditorStyle::pushFilledButton(tone, hover);
    const bool pressed = ImGui::Button(label, ImVec2(width, 0.0f));
    if (role != ButtonRole::Plain) EditorStyle::popFilledButton();
    return pressed;
}

ImVec2 pillSize(const char* label) {
    const float words = ImGui::CalcTextSize(label, nullptr, true).x;
    return ImVec2(words + ImGui::GetStyle().FramePadding.x * 2.0f, ImGui::GetFrameHeight());
}

bool pillButton(const char* label) {
    const ImVec2 size = pillSize(label);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, size.y * 0.5f);
    const bool pressed = actionButton(label, ButtonRole::Confirm, size.x);
    ImGui::PopStyleVar();
    return pressed;
}

bool emptyStateAction(const char* label) {
    const float width = buttonWidth(label);
    centerNextItem(width);
    return actionButton(label, ButtonRole::Plain, width);
}

void centerNextItem(float width) {
    const float room = ImGui::GetContentRegionAvail().x - width;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, room * 0.5f));
}

void flowTo(float width) {
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) ImGui::NewLine();
}

bool segmentedControl(const char* id, const Segment* segments, int count, int* chosen) {
    ImGui::PushID(id);
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float height  = ImGui::GetFrameHeight();
    const float padding = style.FramePadding.x * 1.5f;

    const auto widthOf = [&](int i) {
        return ImGui::CalcTextSize(segments[i].label, nullptr, true).x + padding * 2.0f;
    };
    float width = 0.0f;
    for (int i = 0; i < count; ++i) width += widthOf(i);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float rounding = style.FrameRounding;
    const ImU32 well = ImGui::GetColorU32(ImGuiCol_FrameBg);
    dl->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height), well, rounding);

    bool changed = false;
    float x = origin.x;
    for (int i = 0; i < count; ++i) {
        const float w = widthOf(i);
        const ImVec2 min(x, origin.y);
        const ImVec2 max(x + w, origin.y + height);
        ImGui::SetCursorScreenPos(min);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##segment", ImVec2(w, height)) && *chosen != i) {
            *chosen = i;
            changed = true;
        }
        ImGui::PopID();
        if (segments[i].tooltip) itemTip("%s", segments[i].tooltip);
        const bool picked  = *chosen == i;
        const bool hovered = ImGui::IsItemHovered();
        if (picked || hovered) {
            const ImU32 fill  = ImGui::GetColorU32(picked ? ImGuiCol_Header : ImGuiCol_FrameBgHovered);
            const float inset = EditorStyle::px(SEGMENT_INSET);
            const ImVec2 from(min.x + inset, min.y + inset);
            dl->AddRectFilled(from, ImVec2(max.x - inset, max.y - inset), fill, rounding - inset * 0.5f);
        }
        const ImVec4 text = segments[i].tint ? *segments[i].tint : ImGui::GetStyleColorVec4(ImGuiCol_Text);
        const char*  end  = ImGui::FindRenderedTextEnd(segments[i].label);
        const ImVec2 size = ImGui::CalcTextSize(segments[i].label, end);
        const ImVec2 at(min.x + (w - size.x) * 0.5f, min.y + (height - size.y) * 0.5f);
        const ImVec4 shown = picked ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : text;
        dl->AddText(at, ImGui::ColorConvertFloat4ToU32(shown), segments[i].label, end);
        x += w;
    }
    // Makes the whole control one item again.
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(width, height));
    ImGui::PopID();
    return changed;
}

bool toggleChip(const char* label, bool* on, const ImVec4& color) {
    const auto tint = [&](float alpha) { return EditorStyle::faded(color, alpha); };
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, ImGui::GetFrameHeight() * 0.5f);
    ImGui::PushStyleColor(ImGuiCol_Border, *on ? tint(CHIP_EDGE) : EditorStyle::SWITCH_EDGE);
    ImGui::PushStyleColor(ImGuiCol_Button, *on ? tint(CHIP_FILL) : EditorStyle::CLEAR);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, *on ? tint(CHIP_HOVERED) : EditorStyle::RAISED);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, *on ? tint(CHIP_HELD) : EditorStyle::HOVERED);
    ImGui::PushStyleColor(ImGuiCol_Text, *on ? color : EditorStyle::TEXT_LABEL);
    const bool clicked = ImGui::Button(label);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar();
    if (clicked) *on = !*on;
    return clicked;
}

} // namespace Vkm::Engine
