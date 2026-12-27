#include "chrome/dock_layout.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/style/editor_style.h"

namespace Vkm::Engine {

namespace {

struct Share {
    float share   = 0.0f;
    float floor   = 0.0f;
    float ceiling = 0.0f;
};

constexpr Share HIERARCHY = {0.14f, 200.0f, 300.0f};
constexpr Share INSPECTOR = {0.21f, 300.0f, 420.0f};
constexpr Share BOTTOM    = {0.33f, 220.0f, 340.0f};

constexpr float VIEW_SHARE = 0.4f;  ///< The share of the dockspace's width that the view keeps while the sides can shrink.

// Whole pixels, because ImGui cuts a window's size to them, but not its node's, and nothing would paint the rest of the node.
float sized(const Share& share, float extent) {
    const float wanted = std::round(extent * share.share);
    return std::clamp(wanted, EditorStyle::px(share.floor), EditorStyle::px(share.ceiling));
}

// The tab's id is an internal detail of ImGui, so an update of ImGui may change it.
void openOnTab(ImGuiID node, const char* window) {
    ImGui::DockBuilderGetNode(node)->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr(window));
}

} // namespace

bool hasLayout(unsigned int dockspace) {
    return ImGui::DockBuilderGetNode(dockspace) != nullptr;
}

void buildDefaultLayout(unsigned int dockspace, float width, float height) {
    ImGui::DockBuilderRemoveNode(dockspace);
    ImGui::DockBuilderAddNode(dockspace, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockspace, ImVec2(width, height));

    // The sides are split off first, so they have the full height.
    ImGuiID rest   = 0;
    ImGuiID center = 0;
    const ImGuiID left   = ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Left, 0.2f, nullptr, &rest);
    const ImGuiID right  = ImGui::DockBuilderSplitNode(rest, ImGuiDir_Right, 0.25f, nullptr, &rest);
    const ImGuiID bottom = ImGui::DockBuilderSplitNode(rest, ImGuiDir_Down, 0.25f, nullptr, &center);

    // Set after the splits and not as shares in them, because the first frame can come before the window has its size.
    const float leftWidth  = sized(HIERARCHY, width);
    const float rightWidth = sized(INSPECTOR, width);
    ImGui::DockBuilderSetNodeSize(bottom, ImVec2(width - leftWidth - rightWidth, sized(BOTTOM, height)));
    ImGui::DockBuilderSetNodeSize(left,   ImVec2(leftWidth, height));
    ImGui::DockBuilderSetNodeSize(right,  ImVec2(rightWidth, height));

    ImGui::DockBuilderDockWindow(HIERARCHY_WINDOW,       left);
    ImGui::DockBuilderDockWindow(VIEWPORT_WINDOW,        center);
    ImGui::DockBuilderDockWindow(INSPECTOR_WINDOW,       right);
    ImGui::DockBuilderDockWindow(TERRAIN_WINDOW,         right);
    ImGui::DockBuilderDockWindow(RENDER_SETTINGS_WINDOW, right);
    ImGui::DockBuilderDockWindow(CHAT_WINDOW,            right);
    ImGui::DockBuilderDockWindow(ASSETS_WINDOW,          bottom);
    ImGui::DockBuilderDockWindow(ANIMATION_WINDOW,       bottom);
    ImGui::DockBuilderDockWindow(CONSOLE_WINDOW,         bottom);
    openOnTab(right,  INSPECTOR_WINDOW);
    openOnTab(bottom, ASSETS_WINDOW);
    ImGui::DockBuilderFinish(dockspace);
}

void fitSides(unsigned int dockspace, float width) {
    const ImGuiDockNode* root    = ImGui::DockBuilderGetNode(dockspace);
    const ImGuiDockNode* central = root ? root->CentralNode : nullptr;
    if (!central) return;

    // The nodes beside the view. Going up from the view's node, each split into left and right has another half that does not hold the view.
    struct Side {
        ImGuiDockNode* node  = nullptr;
        float          floor = 0.0f;
    };
    std::vector<Side> sides;
    float taken = 0.0f;
    for (const ImGuiDockNode* at = central; at->ParentNode; at = at->ParentNode) {
        const ImGuiDockNode* split = at->ParentNode;
        if (split->SplitAxis != ImGuiAxis_X) continue;
        const bool     viewFirst = split->ChildNodes[0] == at;
        ImGuiDockNode* other     = split->ChildNodes[viewFirst ? 1 : 0];
        if (!other || !other->IsVisible) continue;
        sides.push_back({other, EditorStyle::px((viewFirst ? INSPECTOR : HIERARCHY).floor)});
        taken += other->SizeRef.x + ImGui::GetStyle().DockingSeparatorSize;
    }

    // A view with less than its share takes width from each side, in proportion to what the side has above its smallest width. A side under its smallest width takes from the view's surplus.
    const float spare = width - taken - width * VIEW_SHARE;
    float above = 0.0f;
    float under = 0.0f;
    for (const Side& side : sides) {
        above += std::max(0.0f, side.node->SizeRef.x - side.floor);
        under += std::max(0.0f, side.floor - side.node->SizeRef.x);
    }
    const bool  shrink = spare < 0.0f;
    const float pool   = shrink ? above : under;
    if (pool <= 0.0f) return;
    const float share = std::min(std::abs(spare), pool) / pool;
    for (const Side& side : sides) {
        const ImVec2 was  = side.node->SizeRef;
        const float  part = shrink ? -std::max(0.0f, was.x - side.floor) : std::max(0.0f, side.floor - was.x);
        if (part == 0.0f) continue;
        const float whole = std::round(was.x + part * share);
        ImGui::DockBuilderSetNodeSize(side.node->ID, ImVec2(whole, std::max(was.y, 1.0f)));
    }
}

bool isBehind(const char* window) {
    const ImGuiWindow* found  = ImGui::FindWindowByName(window);
    const ImGuiDockNode* node = found ? found->DockNode : nullptr;
    return node && node->VisibleWindow && node->VisibleWindow != found;
}

void focusWindows(std::optional<EditorWindow> asked) {
    ImGuiWindow* view = ImGui::FindWindowByName(VIEWPORT_WINDOW);
    if (view && view->LastFrameJustFocused < 0) ImGui::FocusWindow(view);
    if (asked) ImGui::SetWindowFocus(windowName(*asked));
}

void setViewportWindowClass() {
    ImGuiWindowClass viewport;
    viewport.DockNodeFlagsOverrideSet = ImGuiDockNodeFlags_NoTabBar;
    ImGui::SetNextWindowClass(&viewport);
}

} // namespace Vkm::Engine
