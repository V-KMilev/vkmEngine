#include "chrome/toast_stack.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

#include <imgui.h>

#include "chrome/dock_islands.h"
#include "toasts.h"
#include "ui/style/editor_icons.h"
#include "ui/style/editor_style.h"
#include "ui/style/editor_tips.h"
#include "ui/widgets/text_lines.h"

namespace Vkm::Engine::ToastStack {

namespace {

constexpr float FADE_SECONDS  = 0.4f;  ///< At the end of a toast's time.

struct Mark {
    EditorIcon icon = EditorIcon::Info;
    ImVec4     ink  = EditorStyle::TEXT_LABEL;
};

Mark markOf(ToastKind kind) {
    switch (kind) {
        case ToastKind::Info:    return {EditorIcon::Info, EditorStyle::TEXT_LABEL};
        case ToastKind::Done:    return {EditorIcon::Check, EditorStyle::SUCCESS};
        case ToastKind::Warning: return {EditorIcon::Warning, EditorStyle::WARNING};
        case ToastKind::Error:   return {EditorIcon::Error, EditorStyle::DANGER};
    }
    return {};
}

void drawMark(const Mark& mark, ToastKind kind, float side, float alpha) {
    if (kind != ToastKind::Done) {
        inlineIcon(mark.icon, side, ImGui::GetColorU32(EditorStyle::faded(mark.ink, alpha)));
        return;
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(side, side));
    const ImVec2 center(at.x + side * 0.5f, at.y + side * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(center, side * 0.42f, ImGui::GetColorU32(EditorStyle::faded(mark.ink, alpha)));
    const ImU32 tick = ImGui::GetColorU32(EditorStyle::faded(EditorStyle::ACCENT_INK, alpha));
    drawEditorIcon(dl, EditorIcon::Check, center, side * 0.28f, tick);
}

struct Layout {
    ImVec2                                  inner;              ///< The padding inside a toast.
    ImVec2                                  between;            ///< Between the parts of a toast (x) and between toasts (y).
    float                                   glyph      = 0.0f;
    float                                   space      = 0.0f;  ///< Between the icon and the text.
    float                                   stackWidth = 0.0f;
    std::array<TwoLines, Toasts::MAX_SHOWN> laid{};
};

Layout layOut(const std::vector<Toast>& shown) {
    Layout layout;
    layout.inner   = ImVec2(EditorStyle::px(EditorStyle::GUTTER), EditorStyle::px(EditorStyle::PAD));
    layout.between = ImVec2(ImGui::GetStyle().ItemSpacing.x, EditorStyle::px(EditorStyle::TIGHT));
    layout.glyph   = ImGui::GetTextLineHeight();
    layout.space   = ImGui::GetStyle().ItemSpacing.x;
    const float most = EditorStyle::px(EditorStyle::TOAST_WIDTH) - 2.0f * layout.inner.x - layout.glyph
        - layout.space;
    float widest = 0.0f;
    for (size_t i = 0; i < shown.size(); ++i) {
        layout.laid[i] = twoLines(shown[i].message, most);
        widest         = std::max(widest, layout.laid[i].width);
    }
    layout.stackWidth = widest + layout.glyph + layout.space + 2.0f * layout.inner.x;
    return layout;
}

bool drawToast(
    const Toast& toast,
    const TwoLines& lines,
    const Layout& layout,
    ImDrawListSplitter& layers,
    size_t index
) {
    ImDrawList* dl    = ImGui::GetWindowDrawList();
    const float alpha = std::min(1.0f, toast.remaining / FADE_SECONDS);
    const bool failed = toast.kind == ToastKind::Error;
    const ImVec4& rim = failed ? EditorStyle::DANGER : EditorStyle::HAIRLINE_STRONG;

    layers.SetCurrentChannel(dl, 1);
    ImGui::PushID(static_cast<int>(index));
    const ImVec2 inner = layout.inner;
    const float  width = lines.width + layout.glyph + layout.space + 2.0f * inner.x;
    const ImVec2 row   = ImGui::GetCursorScreenPos();
    const ImVec2 start(row.x + (layout.stackWidth - width) * 0.5f, row.y);
    ImGui::SetCursorScreenPos(ImVec2(start.x + inner.x, start.y + inner.y));
    drawMark(markOf(toast.kind), toast.kind, layout.glyph, alpha);
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::PushStyleColor(ImGuiCol_Text, EditorStyle::faded(EditorStyle::TEXT, alpha));
    textLines(lines);
    ImGui::PopStyleColor();
    ImGui::EndGroup();
    const ImVec2 end(start.x + width, ImGui::GetItemRectMax().y + inner.y);
    ImGui::SetCursorScreenPos(start);
    const bool clicked = ImGui::InvisibleButton("##toast", ImVec2(end.x - start.x, end.y - start.y));
    // The whole message is in the tooltip when the toast had to cut it.
    const char* click = toast.opens() ? "Click to see the Console" : "Click to put away";
    if (lines.cut) itemTip("%s\n%s", toast.message.c_str(), click);
    else           itemTip("%s", click);
    ImGui::PopID();
    layers.SetCurrentChannel(dl, 0);
    const float round = EditorStyle::px(EditorStyle::RADIUS_ISLAND);
    // The shadow reaches outside the window of the toasts, which would clip it.
    dl->PushClipRectFullScreen();
    floatShadow(dl, start, end, round, alpha);
    dl->PopClipRect();
    dl->AddRectFilled(start, end, ImGui::GetColorU32(EditorStyle::faded(EditorStyle::MENU, alpha)), round);
    dl->AddRect(start, end, ImGui::GetColorU32(EditorStyle::faded(rim, rim.w * alpha)), round);
    ImGui::SetCursorScreenPos(ImVec2(row.x, end.y + layout.between.y));
    return clicked;
}

} // namespace

std::optional<ConsoleView> draw(Toasts& toasts, float deltaTime, ImVec2 head) {
    toasts.countDown(deltaTime);
    const std::vector<Toast>& shown = toasts.shown();
    if (shown.empty()) return std::nullopt;
    const Layout layout = layOut(shown);

    ImGui::SetNextWindowPos(head, ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
        | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav
        | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##Toasts", nullptr, flags);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImDrawListSplitter layers;
    layers.Split(dl, 2);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, layout.between);
    size_t dismissed = shown.size();
    std::optional<ConsoleView> opened;
    for (size_t i = 0; i < shown.size(); ++i) {
        if (!drawToast(shown[i], layout.laid[i], layout, layers, i)) continue;
        dismissed = i;
        opened    = shown[i].opens();
    }
    ImGui::Dummy(ImVec2(layout.stackWidth, 0.0f));
    ImGui::PopStyleVar();
    layers.Merge(dl);
    toasts.setPaused(ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows));
    ImGui::End();
    if (dismissed < shown.size()) toasts.dismiss(dismissed);
    return opened;
}

} // namespace Vkm::Engine::ToastStack
