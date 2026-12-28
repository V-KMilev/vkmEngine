#pragma once

#include <imgui.h>

namespace Vkm::Engine {

/// Give the item drawn last a tooltip, as ImGui::SetItemTooltip does, with a long text on several lines.
void itemTip(const char* format, ...) IM_FMTARGS(1);

/// Draw @p text in an open tooltip, a long one on several lines.
void tipText(const char* text);

} // namespace Vkm::Engine
