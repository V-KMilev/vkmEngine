#include "ui/widgets/cards.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/style/editor_style.h"
#include "ui/widgets/fields.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine {

namespace {

constexpr const char* CARD_OPEN = "##open";     ///< In ImGui's storage, under the card's own id.
constexpr const char* HEAD_END  = "##headEnd";  ///< In ImGui's storage, one for the window: where the last card's head ended.

constexpr float NO_HEAD = -1.0f;

// Whether nothing was drawn since the last card's head, as after a closed card.
bool rightAfterHead() {
    return ImGui::GetStateStorage()->GetFloat(ImHashStr(HEAD_END), NO_HEAD) == ImGui::GetCursorPosY();
}

bool cardHeader(const char* title, EditorIcon icon, bool defaultOpen, const char* menu) {
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID openId = ImGui::GetID(CARD_OPEN);
    bool open = storage->GetBool(openId, defaultOpen);

    // The line separates the cards of the panel, so it is as wide as the window and not as the rows. Above and below, the rows' clip stands, or a card scrolled out of the window would draw its line outside it.
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float y      = ImGui::GetCursorScreenPos().y;
    const float left   = ImGui::GetWindowPos().x;
    const float right  = left + ImGui::GetWindowWidth();
    const float top    = std::max(y, dl->GetClipRectMin().y);
    const float bottom = std::min(y + 1.0f, dl->GetClipRectMax().y);
    dl->PushClipRect(ImVec2(left, top), ImVec2(right, bottom), false);
    dl->AddLine(ImVec2(left, y + 0.5f), ImVec2(right, y + 0.5f), ImGui::GetColorU32(EditorStyle::HAIRLINE));
    dl->PopClipRect();
    ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::TIGHT)));

    const ImVec2 min    = ImGui::GetCursorScreenPos();
    const float  width  = ImGui::GetContentRegionAvail().x;
    const float  height = EditorStyle::px(EditorStyle::CARD_HEADER);
    ImGui::SetNextItemAllowOverlap();
    if (ImGui::InvisibleButton("##header", ImVec2(width, height))) {
        open = !open;
        storage->SetBool(openId, open);
    }
    const bool hovered = ImGui::IsItemHovered();
    if (menu) ImGui::OpenPopupOnItemClick(menu, ImGuiPopupFlags_MouseButtonRight);

    const ImVec2 max(min.x + width, min.y + height);
    const ImU32 ink   = ImGui::GetColorU32(ImGuiCol_Text);
    const ImU32 label = ImGui::GetColorU32(EditorStyle::TEXT_LABEL);
    const ImU32 faint = ImGui::GetColorU32(hovered ? EditorStyle::TEXT_LABEL : EditorStyle::TEXT_SECONDARY);

    const float side = ImGui::GetFontSize();
    const float midY = (min.y + max.y) * 0.5f;
    const float gap  = EditorStyle::px(EditorStyle::PAD);
    float x = min.x;
    const EditorIcon chevron = open ? EditorIcon::ChevronDown : EditorIcon::ChevronRight;
    drawEditorIcon(dl, chevron, ImVec2(x + side * 0.5f, midY), side * 0.30f, faint);
    x += side + gap;
    if (icon != EditorIcon::None) {
        drawEditorIcon(dl, icon, ImVec2(x + side * 0.5f, midY), side * 0.42f, label);
        x += side + gap;
    }
    EditorStyle::pushHeadingFont();
    dl->AddText(ImVec2(x, midY - ImGui::GetTextLineHeight() * 0.5f), ink, title);
    ImGui::PopFont();

    if (menu) {
        const float button = height - EditorStyle::px(EditorStyle::TIGHT);
        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(max.x - button, min.y + (height - button) * 0.5f));
        menuButton(menu, button);
    }
    storage->SetFloat(ImHashStr(HEAD_END), ImGui::GetCursorPosY());
    return open;
}
} // namespace

void menuButton(const char* popup, float size) {
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::CLEAR);
    if (iconButton("menu", EditorIcon::Ellipsis, "More", size)) ImGui::OpenPopup(popup);
    ImGui::PopStyleColor();
}

bool beginComponentCard(const char* title, EditorIcon icon, bool defaultOpen, const char* menu) {
    ImGui::PushID(title);
    if (!rightAfterHead()) ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::TIGHT)));
    return cardHeader(title, icon, defaultOpen, menu);
}

void endComponentCard() {
    ImGui::PopID();
    if (!rightAfterHead()) ImGui::Dummy(ImVec2(0.0f, EditorStyle::px(EditorStyle::TIGHT)));
}

namespace {

// In design pixels.
constexpr float CHIP_HEIGHT = 22.0f;
constexpr float CHIP_INSET  = 10.0f;  ///< From a chip's left end to its icon.

} // namespace

bool componentChip(const char* title, EditorIcon icon) {
    ImGui::PushID(title);
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    const float  height = EditorStyle::px(CHIP_HEIGHT);
    const float  inset  = EditorStyle::px(CHIP_INSET);
    EditorStyle::pushCaptionFont();
    const float  side  = ImGui::GetFontSize();
    const ImVec2 words = ImGui::CalcTextSize(title);
    ImGui::PopFont();
    const float textX = at.x + inset + side + EditorStyle::px(EditorStyle::TIGHT);
    const float width = textX - at.x + words.x + height;

    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##chip", ImVec2(width, height));
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const ImGuiLastItemData chip = g.LastItemData;
    const bool hovered = ImGui::IsItemHovered();
    ImGui::SetCursorScreenPos(ImVec2(at.x + width - height, at.y));
    const bool removed = ImGui::InvisibleButton("##remove", ImVec2(height, height));
    const bool hot     = ImGui::IsItemHovered();
    ImGui::SetItemTooltip("Remove %s", title);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(at.x + width, at.y + height);
    const float  midY  = at.y + height * 0.5f;
    const float  round = height * 0.5f;
    const ImU32  fill  = ImGui::GetColorU32(hovered || hot ? EditorStyle::HOVERED : EditorStyle::RAISED);
    dl->AddRectFilled(at, max, fill, round);
    dl->AddRect(at, max, ImGui::GetColorU32(EditorStyle::HAIRLINE), round);
    const ImU32 label = ImGui::GetColorU32(EditorStyle::TEXT_LABEL);
    drawEditorIcon(dl, icon, ImVec2(at.x + inset + side * 0.5f, midY), side * 0.40f, label);
    EditorStyle::pushCaptionFont();
    dl->AddText(ImVec2(textX, midY - words.y * 0.5f), label, title);
    ImGui::PopFont();
    const ImU32 cross = ImGui::GetColorU32(hot ? EditorStyle::DANGER : EditorStyle::TEXT_SECONDARY);
    drawEditorIcon(dl, EditorIcon::Cross, ImVec2(max.x - height * 0.5f, midY), side * 0.30f, cross);

    g.LastItemData = chip;
    ImGui::PopID();
    return removed;
}


bool removeButton(const char* id, const char* tooltip) {
    // In screen coordinates: inside a group, SameLine counts its offset from the group's left, which would put a key row's cross past the window's edge.
    const float side  = ImGui::GetFrameHeight();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(right - side, ImGui::GetCursorScreenPos().y));
    const ImVec2 at = ImGui::GetCursorScreenPos();
    const bool hot  = ImGui::IsMouseHoveringRect(at, ImVec2(at.x + side, at.y + side));
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::CLEAR);
    const ImVec4 ink   = hot ? EditorStyle::DANGER : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    const bool pressed = iconButton(id, EditorIcon::Cross, tooltip, side, &ink);
    ImGui::PopStyleColor();
    return pressed;
}

float removeRoom() {
    return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
}

void cardNote(Note kind, const char* format, ...) {
    const ImVec4 color = kind == Note::Danger ? EditorStyle::DANGER
                           : kind == Note::Warning ? EditorStyle::WARNING
                           : EditorStyle::TEXT_SECONDARY;
    const EditorIcon icon = kind == Note::Danger ? EditorIcon::Error
                           : kind == Note::Warning ? EditorIcon::Warning
                           : EditorIcon::Info;
    const float side = ImGui::GetTextLineHeight();
    inlineIcon(icon, side, ImGui::GetColorU32(color));
    ImGui::SameLine(0.0f, EditorStyle::px(EditorStyle::TIGHT));
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(0.0f);
    va_list args;
    va_start(args, format);
    ImGui::TextV(format, args);
    va_end(args);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}


namespace {

constexpr const char* SOME_DIFFER = "Some of these differ across the selection";

} // namespace

bool foldRow(const char* label, bool& open, bool overridden, bool mixed) {
    const char*  shown  = ImGui::FindRenderedTextEnd(label);
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    const float  height = ImGui::GetFrameHeight();
    const float  side   = ImGui::GetFontSize();
    const float  gap    = EditorStyle::px(EditorStyle::TIGHT);
    const float  text   = ImGui::CalcTextSize(label, shown).x;
    const float  dashX  = at.x + side + gap + text + EditorStyle::px(EditorStyle::PAD);
    const float  end    = mixed ? dashX + ImGui::CalcTextSize(MIXED_DASH).x : at.x + side + gap + text;
    const float  width  = end - at.x + ImGui::GetStyle().FramePadding.x;
    ImGui::PushID(label);
    if (ImGui::InvisibleButton("##fold", ImVec2(width, height))) open = !open;
    ImGui::PopID();
    if (mixed) ImGui::SetItemTooltip("%s", SOME_DIFFER);

    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float midY = at.y + height * 0.5f;
    const ImU32 marked  = ImGui::GetColorU32(hovered ? EditorStyle::ACCENT_HOV : EditorStyle::ACCENT);
    const ImU32 plain   = ImGui::GetColorU32(hovered ? ImGuiCol_Text : ImGuiCol_TextDisabled);
    const ImU32 chevron = overridden ? marked : plain;
    const ImU32 words   = overridden ? marked : ImGui::GetColorU32(ImGuiCol_Text);
    const EditorIcon sign = open ? EditorIcon::ChevronDown : EditorIcon::ChevronRight;
    drawEditorIcon(dl, sign, ImVec2(at.x + side * 0.5f, midY), side * 0.32f, chevron);
    const ImVec2 textAt(at.x + side + gap, midY - ImGui::GetTextLineHeight() * 0.5f);
    dl->AddText(textAt, words, label, shown);
    if (mixed) dl->AddText(ImVec2(dashX, textAt.y), ImGui::GetColorU32(ImGuiCol_Text), MIXED_DASH);
    return open;
}

namespace {

bool storedFold(const char* label, bool defaultOpen, bool overridden, bool mixed) {
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID id = ImGui::GetID(label);
    const bool was = storage->GetBool(id, defaultOpen);
    bool open = was;
    if (foldRow(label, open, overridden, mixed) != was) storage->SetBool(id, open);
    return open;
}

} // namespace

bool beginFold(const char* label, bool defaultOpen, bool overridden) {
    if (!storedFold(label, defaultOpen, overridden, false)) return false;
    ImGui::PushID(label);
    ImGui::Indent(EditorStyle::px(EditorStyle::INDENT));
    return true;
}

void endFold() {
    ImGui::Unindent(EditorStyle::px(EditorStyle::INDENT));
    ImGui::PopID();
}

void openFold(const char* label) {
    ImGui::GetStateStorage()->SetBool(ImGui::GetID(label), true);
}

bool sectionFold(const char* label, bool defaultOpen, bool overridden, bool mixed) {
    EditorStyle::pushHeadingFont();
    const bool open = storedFold(label, defaultOpen, overridden, mixed);
    ImGui::PopFont();
    return open;
}

bool moreFold(int rows, bool overridden, bool mixed) {
    if (rows == 0) return false;
    ImGuiStorage* storage = ImGui::GetStateStorage();
    const ImGuiID id = ImGui::GetID("##more");
    bool open = storage->GetBool(id, false);

    char count[16];
    std::snprintf(count, sizeof(count), "%d", rows);
    const char*  word   = "More";
    const ImVec2 at     = ImGui::GetCursorScreenPos();
    const float  height = ImGui::GetFrameHeight();
    const float  side   = ImGui::GetFontSize();
    const float  gap    = EditorStyle::px(EditorStyle::TIGHT);
    const float  wordW  = ImGui::CalcTextSize(word).x;
    EditorStyle::pushCaptionFont();
    const ImVec2 countSize = ImGui::CalcTextSize(count);
    ImGui::PopFont();
    const float countX = at.x + side + gap + wordW + EditorStyle::px(EditorStyle::PAD);
    const float dashX  = countX + countSize.x + EditorStyle::px(EditorStyle::PAD);
    const float end    = mixed ? dashX + ImGui::CalcTextSize(MIXED_DASH).x : countX + countSize.x;
    const float width  = end - at.x + ImGui::GetStyle().FramePadding.x;
    if (ImGui::InvisibleButton("##more", ImVec2(width, height))) {
        open = !open;
        storage->SetBool(id, open);
    }
    if (mixed) ImGui::SetItemTooltip("%s", SOME_DIFFER);

    const ImVec4& rest = overridden ? EditorStyle::ACCENT : EditorStyle::TEXT_SECONDARY;
    const ImVec4& hot  = overridden ? EditorStyle::ACCENT_HOV : EditorStyle::TEXT_LABEL;
    const ImU32 ink = ImGui::GetColorU32(ImGui::IsItemHovered() ? hot : rest);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float midY = at.y + height * 0.5f;
    const EditorIcon chevron = open ? EditorIcon::ChevronDown : EditorIcon::ChevronRight;
    drawEditorIcon(dl, chevron, ImVec2(at.x + side * 0.5f, midY), side * 0.32f, ink);
    dl->AddText(ImVec2(at.x + side + gap, midY - ImGui::GetTextLineHeight() * 0.5f), ink, word);
    EditorStyle::pushCaptionFont();
    dl->AddText(ImVec2(countX, midY - countSize.y * 0.5f), ink, count);
    ImGui::PopFont();
    if (mixed) {
        const ImVec2 dashAt(dashX, midY - ImGui::GetTextLineHeight() * 0.5f);
        dl->AddText(dashAt, ImGui::GetColorU32(ImGuiCol_Text), MIXED_DASH);
    }
    return open;
}

} // namespace Vkm::Engine
