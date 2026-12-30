#pragma once

#include <vector>

#include <imgui.h>

#include "chat/chat_text.h"

namespace Vkm::Engine {

/**
 * @brief Begin a box in the chat, as wide as its window and as high as what is drawn before its ImGui::EndChild.
 *
 * @param id    Unique in the window.
 * @param fill  The color behind what it holds.
 * @param flags Of the child window that it is.
 */
void beginBox(const char* id, const ImVec4& fill, ImGuiWindowFlags flags = ImGuiWindowFlags_None);

/// Leave room between two parts that do not belong together.
void drawGap();

/**
 * @brief Draw what an agent wrote, one part under the other.
 *
 * A click on a link opens its address in the person's browser.
 */
void drawBlocks(const std::vector<ChatBlock>& blocks);

} // namespace Vkm::Engine
