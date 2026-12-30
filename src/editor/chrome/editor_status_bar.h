#pragma once

namespace Vkm::Engine {

class Activity;
class AgentDoor;
class ConsolePanel;
struct EditorContext;

/**
 * @brief The status bar at the bottom of the editor.
 *
 * It keeps no state of its own.
 */
namespace EditorStatusBar {

/**
 * @brief The height of the bar.
 *
 * Call it only inside an ImGui frame.
 *
 * @return Screen pixels.
 */
float height();

/**
 * @brief Draw the bar into the current window.
 *
 * @param ec       The editor context. A click on the path of the selected entity changes the selection.
 * @param console  Supplies the number of warnings.
 * @param activity The work going on in the background.
 * @param agents   The AI agents that work in the project.
 */
void draw(EditorContext& ec, ConsolePanel& console, const Activity& activity, const AgentDoor& agents);

} // namespace EditorStatusBar

} // namespace Vkm::Engine
