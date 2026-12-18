#include "chrome/dock_islands.h"

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/style/editor_style.h"
#include "ui/widgets/surfaces.h"

namespace Vkm::Engine {

namespace {

void maskCorners(ImDrawList* dl, const ImRect& rect, float radius, ImU32 color) {
    // The point, the direction into the rectangle, and where its arc starts, in twelfths of a turn. Each arc runs back a quarter turn, so the shape winds clockwise, as ImGui's fills require.
    const struct {
        ImVec2 corner;
        ImVec2 inward;
        int    from;
    } corners[4] = {
        {rect.GetTL(), ImVec2(1.0f, 1.0f), 9},
        {rect.GetTR(), ImVec2(-1.0f, 1.0f), 12},
        {rect.GetBR(), ImVec2(-1.0f, -1.0f), 3},
        {rect.GetBL(), ImVec2(1.0f, -1.0f), 6},
    };
    for (const auto& c : corners) {
        const ImVec2 center(c.corner.x + c.inward.x * radius, c.corner.y + c.inward.y * radius);
        dl->PathLineTo(c.corner);
        dl->PathArcToFast(center, radius, c.from, c.from - 3);
        dl->PathFillConcave(color);
    }
}

void drawPills(ImDrawList* dl, const ImGuiTabBar& bar, const ImGuiWindow* shown, int frame) {
    for (const ImGuiTabItem& tab : bar.Tabs) {
        if (!tab.Window || tab.LastFrameVisible != frame) continue;
        const ImGuiItemStatusFlags status = tab.Window->DC.DockTabItemStatusFlags;
        const bool isShown   = tab.Window == shown;
        const bool isHovered = (status & ImGuiItemStatusFlags_HoveredRect) != 0;
        if (!isShown && !isHovered) continue;
        const ImRect& item = tab.Window->DC.DockTabItemRect;
        tabPill(dl, ImVec2(item.Min.x, bar.BarRect.Min.y), ImVec2(item.Max.x, bar.BarRect.Max.y), isShown);
    }
}

void drawTabStrip(const ImGuiDockNode& node, int frame) {
    const ImGuiTabBar& bar = *node.TabBar;
    const ImGuiDockNode* host = node.HostWindow->DockNodeAsHost;
    ImDrawList* dl = node.HostWindow->DrawList;

    // A group that floats outside the dockspace has a tab bar only as tall as a field, while its windows leave the room of a title. The surface covers the taller of the two.
    const bool   floating = host && !host->IsDockSpace();
    const float  rounding = floating ? node.HostWindow->WindowRounding : 0.0f;
    const float  height   = ImMax(bar.BarRect.GetHeight(), node.VisibleWindow->TitleBarHeight);
    const ImRect strip(node.Pos, ImVec2(node.Pos.x + node.Size.x, node.Pos.y + height));

    dl->ChannelsSetCurrent(DOCKING_HOST_DRAW_CHANNEL_BG);
    const ImU32 panel = ImGui::GetColorU32(EditorStyle::PANEL);
    dl->AddRectFilled(strip.Min, strip.Max, panel, rounding, ImDrawFlags_RoundCornersTop);
    // A single panel's name is a heading, with no highlight and no line under it.
    if (bar.TabsActiveCount > 1) {
        dl->PushClipRect(strip.Min, strip.Max, true);
        drawPills(dl, bar, node.VisibleWindow, frame);
        dl->PopClipRect();
        const ImU32 line = ImGui::GetColorU32(EditorStyle::HAIRLINE);
        dl->AddLine(ImVec2(strip.Min.x, strip.Max.y - 0.5f), ImVec2(strip.Max.x, strip.Max.y - 0.5f), line);
    }
    dl->ChannelsSetCurrent(DOCKING_HOST_DRAW_CHANNEL_FG);
}

void drawIsland(const ImGuiDockNode& node, int frame) {
    const bool tabs = node.TabBar && node.VisibleWindow && !node.IsHiddenTabBar() && !node.IsNoTabBar();
    if (tabs) drawTabStrip(node, frame);

    const ImGuiDockNode* host = node.HostWindow->DockNodeAsHost;
    if (!host || !host->IsDockSpace()) return;
    ImDrawList* dl     = node.HostWindow->DrawList;
    const ImRect rect  = node.Rect();
    const float radius = EditorStyle::px(EditorStyle::RADIUS_ISLAND);
    // A window with no background shows the scene.
    const bool    scene = node.VisibleWindow && (node.VisibleWindow->Flags & ImGuiWindowFlags_NoBackground);
    const ImVec4& edge  = scene ? EditorStyle::HAIRLINE_STRONG : EditorStyle::HAIRLINE;
    // A window can end one row of pixels before its node, and nothing paints that row. The translucent border would get stronger there with each frame.
    if (!scene) dl->AddRect(rect.Min, rect.Max, ImGui::GetColorU32(EditorStyle::PANEL));
    maskCorners(dl, rect, radius, ImGui::GetColorU32(EditorStyle::GAP));
    dl->AddRect(rect.Min, rect.Max, ImGui::GetColorU32(edge), radius);
}

} // namespace

void islandDockSpace(ImGuiID dockspace, ImVec2 size) {
    // ImGui adds the frame padding twice before the first label, so it is half the inset of a title.
    const float inset = EditorStyle::px(EditorStyle::TITLE_INSET * 0.5f);
    const ImVec2 padding(inset, EditorStyle::paddingFor(EditorStyle::TAB_STRIP));
    EditorStyle::pushSurface(EditorStyle::Surface::Frame);
    ImGui::PushStyleColor(ImGuiCol_Border, EditorStyle::CLEAR);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(EditorStyle::px(EditorStyle::PAD), 0.0f));
    EditorStyle::pushHeadingFont();
    ImGui::DockSpace(dockspace, size);
    ImGui::PopFont();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    EditorStyle::popSurface();

    const ImGuiContext& g = *ImGui::GetCurrentContext();
    for (const ImGuiStoragePair& pair : g.DockContext.Nodes.Data) {
        const ImGuiDockNode* node = static_cast<const ImGuiDockNode*>(pair.val_p);
        if (!node || !node->IsLeafNode() || !node->IsVisible || !node->HostWindow) continue;
        if (node->LastFrameActive != g.FrameCount) continue;
        drawIsland(*node, g.FrameCount);
    }
}

void floatShadow(ImDrawList* dl, ImVec2 min, ImVec2 max, float rounding, float opacity) {
    constexpr int RINGS = 18;  // How far the shadow reaches, in pixels.
    constexpr float DARKEST    = 0.30f;  // The opacity next to the rectangle.
    constexpr float RISE_SHARE = 0.35f;  // The reach above the rectangle, as a share of the reach below it.

    for (int ring = 1; ring <= RINGS; ++ring) {
        const float  reach = static_cast<float>(ring);
        const float  fade  = 1.0f - reach / static_cast<float>(RINGS + 1);
        const ImU32  shade = ImGui::GetColorU32(
            EditorStyle::faded(EditorStyle::SHADOW, DARKEST * fade * fade * opacity)
        );
        const ImVec2 from(min.x - reach, min.y - reach * RISE_SHARE);
        const ImVec2 to(max.x + reach, max.y + reach);
        dl->AddRect(from, to, shade, rounding + reach, 0, 1.5f);
    }
}

void drawFloatingEdges() {
    const ImU32 edge = ImGui::GetColorU32(EditorStyle::HAIRLINE_STRONG);
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    for (ImGuiWindow* window : g.Windows) {
        if (!window->Active || window->Hidden || window->DockIsActive) continue;
        // ImGui's window for widgets that are drawn outside any window.
        if (window->IsFallbackWindow && !window->WriteAccessed) continue;
        const ImGuiWindowFlags flags = window->Flags;
        const bool popup = (flags & (ImGuiWindowFlags_Popup | ImGuiWindowFlags_Tooltip)) != 0;
        const bool child = (flags & ImGuiWindowFlags_ChildWindow) && !popup;
        if (child || (flags & ImGuiWindowFlags_NoBackground)) continue;

        ImDrawList* dl   = window->DrawList;
        const ImVec2 min = window->Pos;
        const ImVec2 max(window->Pos.x + window->Size.x, window->Pos.y + window->Size.y);
        dl->PushClipRectFullScreen();
        // A window outside the main window has nothing around it for a shadow to fall on.
        if (!window->ViewportOwned) floatShadow(dl, min, max, window->WindowRounding, 1.0f);
        dl->AddRect(min, max, edge, window->WindowRounding);
        dl->PopClipRect();
    }
}

} // namespace Vkm::Engine
