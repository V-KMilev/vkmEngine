#include "ui/style/editor_tips.h"

#include <cstdarg>

#include <imgui.h>
#include <imgui_internal.h>

namespace Vkm::Engine {

namespace {

constexpr float WIDTH = 35.0f;  ///< The widest that a tooltip's text may be, in heights of its letters.

void drawWrapped(const char* text, const char* end) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * WIDTH);
    ImGui::TextUnformatted(text, end);
    ImGui::PopTextWrapPos();
}

} // namespace

void itemTip(const char* format, ...) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) return;
    if (!ImGui::BeginTooltipEx(ImGuiTooltipFlags_OverridePrevious, ImGuiWindowFlags_None)) return;
    const char* text = nullptr;
    const char* end  = nullptr;
    va_list words;
    va_start(words, format);
    ImFormatStringToTempBufferV(&text, &end, format, words);
    va_end(words);
    drawWrapped(text, end);
    ImGui::EndTooltip();
}

void tipText(const char* text) {
    drawWrapped(text, nullptr);
}

} // namespace Vkm::Engine
