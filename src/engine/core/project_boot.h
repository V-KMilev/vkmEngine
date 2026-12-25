#pragma once

namespace Vkm::Engine {

struct FrameContext;
struct Project;

/**
 * @brief Give the session @p project, in the one order every host takes it: the project, the clock's tick rate, the input's actions, the net session's game, then graphics' project settings.
 *
 * Call it before anything ticks or joins, and again when the editor edits the project. A game's changes to the look stay unless @p project brings other render settings.
 *
 * @param session The session's services.
 * @param project What project.json says; may be `session.project`.
 */
void openProject(FrameContext& session, const Project& project);

} // namespace Vkm::Engine
