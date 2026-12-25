#pragma once

#include <string>
#include <vector>

namespace Vkm::Engine {

struct EditorState;

/// Imports the kinds of files that the editor can read.
namespace FileImport {

/**
 * @brief Import each file in the background: copy it into the project if it is outside, cook it and load it.
 *
 * A model is placed in the open world as one undo step and selected, unless another world was opened meanwhile or the game is playing. A font is added to the project's (Project::fonts), as one undo step too.
 *
 * @param paths Absolute, or relative to the project's root.
 * @param state Its cook does the work, and its toasts say how it went.
 */
void importFiles(const std::vector<std::string>& paths, EditorState& state);

} // namespace FileImport

} // namespace Vkm::Engine
