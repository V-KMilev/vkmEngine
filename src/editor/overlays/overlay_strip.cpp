#include "overlays/overlay_strip.h"

#include <imgui.h>

namespace Vkm::Engine::OverlayStrip {

bool beginColumn(const char* id, Edge edge) {
    const float x = edge == Edge::Left ? inset() : ImGui::GetWindowSize().x - inset() - columnWidth();
    ImGui::SetCursorPos(ImVec2(x, inset()));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorStyle::OVERLAY_BG);
    ImGui::PushStyleColor(ImGuiCol_Border, EditorStyle::OVERLAY_EDGE);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, rounding());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad(), pad()));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap(), gap()));
    const bool open = ImGui::BeginChild(
        id,
        ImVec2(columnWidth(), 0.0f),
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse
    );
    // A control on a strip has no background and no edge until the pointer is over it.
    ImGui::PushStyleColor(ImGuiCol_Button, EditorStyle::CLEAR);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, EditorStyle::CLEAR);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    return open;
}

void end() {
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

} // namespace Vkm::Engine::OverlayStrip
