#pragma once

#include <cstdint>

#include <imgui.h>

#include "system/render/editor_render_hooks.h"

namespace Vkm::Engine {

/// Where a picture is drawn, in screen pixels.
struct PicturePlace {
    ImVec2 min;              ///< The top left corner.
    ImVec2 max;              ///< The bottom right corner.
    float  rounding = 0.0f;  ///< The radius of the corners.
};

/**
 * @brief Draw @p picture the right way up.
 *
 * A GpuTextureId has its bottom row first, and ImGui expects the top row first.
 *
 * @param dl      Takes the picture.
 * @param picture The picture.
 * @param at      Where to draw it.
 * @param tint    Multiplies the picture's color.
 */
inline void addPicture(ImDrawList* dl, GpuTextureId picture, const PicturePlace& at, ImU32 tint) {
    const auto id = static_cast<ImTextureID>(static_cast<intptr_t>(picture));
    dl->AddImageRounded(id, at.min, at.max, ImVec2(0.0f, 1.0f), ImVec2(1.0f, 0.0f), tint, at.rounding);
}

/**
 * @brief Add @p picture as an ImGui item at the cursor, the right way up.
 *
 * @param picture The picture.
 * @param size    In screen pixels.
 * @param tint    Multiplies the picture's color.
 */
inline void pictureItem(GpuTextureId picture, ImVec2 size, ImU32 tint) {
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const ImVec2 max(min.x + size.x, min.y + size.y);
    ImGui::Dummy(size);
    if (ImGui::IsItemVisible()) addPicture(ImGui::GetWindowDrawList(), picture, {min, max}, tint);
}

} // namespace Vkm::Engine
