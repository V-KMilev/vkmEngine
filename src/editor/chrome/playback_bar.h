#pragma once

namespace Vkm::Engine {

struct EditorContext;

/**
 * @brief The play controls in the middle of the top bar.
 *
 * What each one does is in PlaySession.
 */
namespace PlaybackBar {

/**
 * @brief The width of the controls, the same whether a session runs or not.
 *
 * Call it only inside an ImGui frame.
 *
 * @param ec The editor context, for its clock.
 * @return Screen pixels.
 */
float width(const EditorContext& ec);

/**
 * @brief Draw the controls at the cursor, as tall as a field.
 *
 * @param ec The editor context.
 */
void draw(EditorContext& ec);

} // namespace PlaybackBar

} // namespace Vkm::Engine
