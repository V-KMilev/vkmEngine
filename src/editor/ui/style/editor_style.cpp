#include "ui/style/editor_style.h"

#include <imgui.h>


namespace Vkm::Engine {

namespace {
ImFont* g_headingFont = nullptr;
ImFont* g_codeFont    = nullptr;
} // namespace

ImFont* EditorStyle::headingFont() { return g_headingFont; }

void EditorStyle::setHeadingFont(ImFont* font) { g_headingFont = font; }

ImFont* EditorStyle::codeFont() { return g_codeFont; }

void EditorStyle::setCodeFont(ImFont* font) { g_codeFont = font; }

void EditorStyle::pushSurface(Surface surface) {
    const ImVec4& shade = surface == Surface::Frame ? GAP : PANEL;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, shade);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, shade);
}

void EditorStyle::popSurface() { ImGui::PopStyleColor(2); }

void EditorStyle::pushFilledButton(const ImVec4& tone, const ImVec4& hover) {
    ImGui::PushStyleColor(ImGuiCol_Button, tone);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, tone);
    ImGui::PushStyleColor(ImGuiCol_Text, ACCENT_INK);
}

void EditorStyle::popFilledButton() { ImGui::PopStyleColor(4); }

namespace {
constexpr ImGuiCol DOCKED_TAB_SHADES[] = {
    ImGuiCol_Tab, ImGuiCol_TabHovered, ImGuiCol_TabSelected, ImGuiCol_TabSelectedOverline,
    ImGuiCol_TabDimmed, ImGuiCol_TabDimmedSelected, ImGuiCol_TabDimmedSelectedOverline,
};  ///< The colors that ImGui draws a docked window's tab in. islandDockSpace draws the tab instead.
} // namespace

void EditorStyle::pushTitleBar() {
    const ImVec4 shade = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    ImGui::PushStyleColor(ImGuiCol_TitleBg, shade);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, shade);
    ImGui::PushStyleColor(ImGuiCol_TitleBgCollapsed, shade);
    for (const ImGuiCol tab : DOCKED_TAB_SHADES) ImGui::PushStyleColor(tab, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(px(TITLE_INSET), paddingFor(TAB_STRIP)));
    // ImGui draws a line under a title as thick as the frame border.
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    pushHeadingFont();
}

void EditorStyle::popTitleBar() {
    ImGui::PopFont();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3 + IM_ARRAYSIZE(DOCKED_TAB_SHADES));
}

namespace {

constexpr ImVec4 NONE(0.0f, 0.0f, 0.0f, 0.0f);

constexpr ImVec4 lift(float share) { return EditorStyle::faded(EditorStyle::HAIRLINE, share); }

void setMetrics(ImGuiStyle& style) {
    using namespace EditorStyle;
    // drawFloatingEdges draws the edges, so ImGui's own borders are off.
    style.WindowRounding    = RADIUS_ISLAND;
    style.WindowBorderSize  = 0.0f;
    style.WindowPadding     = ImVec2(GUTTER, PAD);
    style.WindowTitleAlign  = ImVec2(0.0f, 0.5f);
    style.FrameRounding     = RADIUS_FIELD;
    style.FramePadding      = ImVec2(PAD, 0.0f);
    style.FrameBorderSize   = 1.0f;
    style.PopupRounding     = RADIUS_POPUP;
    style.PopupBorderSize   = 0.0f;
    style.GrabRounding      = 4.0f;
    style.GrabMinSize       = 10.0f;
    style.ItemSpacing       = ImVec2(PAD, TIGHT);
    style.ItemInnerSpacing  = ImVec2(6, 4);
    style.IndentSpacing     = INDENT;
    style.ScrollbarSize     = 8.0f;
    style.ScrollbarRounding = 4.0f;
    style.ScrollbarPadding  = 2.0f;

    style.DockingSeparatorSize = ISLAND_GAP;
    // For a tab bar inside a window. islandDockSpace draws a docked panel's tab.
    style.TabRounding             = RADIUS_FIELD;
    style.TabBorderSize           = 0.0f;
    style.TabBarBorderSize        = 0.0f;
    style.TabBarOverlineSize      = 2.0f;
    style.ChildRounding           = RADIUS_FIELD;
    style.ChildBorderSize         = 1.0f;
    style.CellPadding             = ImVec2(6, 3);
    style.SeparatorTextBorderSize = 1.0f;
    style.SeparatorTextAlign      = ImVec2(0.0f, 0.5f);
    style.SeparatorTextPadding    = ImVec2(16.0f, 4.0f);

    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.WindowMinSize            = ImVec2(220.0f, 140.0f);
    style.DisabledAlpha            = 0.45f;

    style.HoverDelayNormal         = 0.4f;
    style.HoverFlagsForTooltipMouse = ImGuiHoveredFlags_Stationary | ImGuiHoveredFlags_DelayNormal
        | ImGuiHoveredFlags_AllowWhenDisabled;
}

void setSurfaceColors(ImVec4* c) {
    using namespace EditorStyle;
    c[ImGuiCol_Text]                  = TEXT;
    c[ImGuiCol_TextDisabled]          = TEXT_SECONDARY;
    c[ImGuiCol_TextLink]              = ACCENT_HOV;
    c[ImGuiCol_TextSelectedBg]        = faded(ACCENT, 0.30f);
    c[ImGuiCol_InputTextCursor]       = ACCENT;

    c[ImGuiCol_WindowBg]              = PANEL;
    c[ImGuiCol_ChildBg]               = NONE;
    c[ImGuiCol_PopupBg]               = MENU;
    c[ImGuiCol_MenuBarBg]             = GAP;
    c[ImGuiCol_Border]                = HAIRLINE;
    c[ImGuiCol_BorderShadow]          = NONE;
    c[ImGuiCol_Separator]             = HAIRLINE;
    c[ImGuiCol_SeparatorHovered]      = HAIRLINE_STRONG;
    c[ImGuiCol_SeparatorActive]       = faded(ACCENT, 0.70f);
    c[ImGuiCol_TreeLines]             = HAIRLINE;

    c[ImGuiCol_FrameBg]               = FIELD;
    c[ImGuiCol_FrameBgHovered]        = RAISED;
    c[ImGuiCol_FrameBgActive]         = HOVERED;
    c[ImGuiCol_Button]                = RAISED;
    c[ImGuiCol_ButtonHovered]         = HOVERED;
    c[ImGuiCol_ButtonActive]          = PRESSED;
    c[ImGuiCol_Header]                = ACCENT_TINT;
    c[ImGuiCol_HeaderHovered]         = lift(0.05f);
    c[ImGuiCol_HeaderActive]          = lift(0.09f);
    c[ImGuiCol_CheckMark]             = ACCENT;
    c[ImGuiCol_SliderGrab]            = ACCENT;
    c[ImGuiCol_SliderGrabActive]      = ACCENT_HOV;
}

void setChromeColors(ImVec4* c) {
    using namespace EditorStyle;
    // islandDockSpace draws the strip, and pushTitleBar sets the color of a window that draws its own title.
    c[ImGuiCol_TitleBg]                   = NONE;
    c[ImGuiCol_TitleBgActive]             = NONE;
    c[ImGuiCol_TitleBgCollapsed]          = NONE;
    c[ImGuiCol_Tab]                       = NONE;
    c[ImGuiCol_TabDimmed]                 = NONE;
    c[ImGuiCol_TabHovered]                = lift(0.05f);
    c[ImGuiCol_TabSelected]               = RAISED;
    c[ImGuiCol_TabDimmedSelected]         = RAISED;
    c[ImGuiCol_TabSelectedOverline]       = ACCENT;
    c[ImGuiCol_TabDimmedSelectedOverline] = faded(ACCENT, 0.45f);

    c[ImGuiCol_ScrollbarBg]           = NONE;
    c[ImGuiCol_ScrollbarGrab]         = lift(0.10f);
    c[ImGuiCol_ScrollbarGrabHovered]  = lift(0.18f);
    c[ImGuiCol_ScrollbarGrabActive]   = lift(0.28f);
    c[ImGuiCol_ResizeGrip]            = NONE;
    c[ImGuiCol_ResizeGripHovered]     = HAIRLINE_STRONG;
    c[ImGuiCol_ResizeGripActive]      = faded(ACCENT, 0.70f);

    c[ImGuiCol_PlotLines]             = ACCENT_HOV;
    c[ImGuiCol_PlotLinesHovered]      = ACCENT_HOV;
    c[ImGuiCol_PlotHistogram]         = faded(ACCENT_HOV, 0.85f);
    c[ImGuiCol_PlotHistogramHovered]  = ACCENT_HOV;
    c[ImGuiCol_TableHeaderBg]         = RAISED;
    c[ImGuiCol_TableBorderStrong]     = HAIRLINE;
    c[ImGuiCol_TableBorderLight]      = HAIRLINE;
    c[ImGuiCol_TableRowBgAlt]         = ImVec4(1.00f, 1.00f, 1.00f, 0.025f);

    c[ImGuiCol_DragDropTarget]        = ACCENT;
    c[ImGuiCol_DockingPreview]        = faded(ACCENT, 0.35f);
    c[ImGuiCol_DockingEmptyBg]        = GAP;
    c[ImGuiCol_NavCursor]             = ACCENT;
    c[ImGuiCol_NavWindowingHighlight] = ImVec4(1.00f, 1.00f, 1.00f, 0.70f);
    c[ImGuiCol_NavWindowingDimBg]     = ImVec4(0.02f, 0.02f, 0.03f, 0.55f);
    c[ImGuiCol_ModalWindowDimBg]      = ImVec4(0.02f, 0.02f, 0.03f, 0.60f);
}

} // namespace

void applyEditorTheme(float scale) {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    setMetrics(style);
    style.ScaleAllSizes(scale);
    // Set after the scaling, which rounds down to whole pixels: this value needs its half pixel.
    style.FramePadding.y = (EditorStyle::FIELD_HEIGHT - EditorStyle::REFERENCE_FONT_SIZE) * 0.5f * scale;
    setSurfaceColors(style.Colors);
    setChromeColors(style.Colors);
}

} // namespace Vkm::Engine
