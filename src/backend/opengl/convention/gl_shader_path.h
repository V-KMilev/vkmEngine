#pragma once

#include <string>
#include <string_view>

namespace Vkm::Engine {

/**
 * @brief Where this backend's programs are read from, whatever the working directory: its folder in Roots::SHADERS_FOLDER, in Roots::engineRoot().
 *
 * Every program is named under it, as "scene/skybox".
 *
 * @return Its absolute path.
 */
std::string shaderPath();

/**
 * @brief The name of the editor's program @p name under shaderPath(), in the folder no package carries (Roots::EDITOR_PROGRAMS).
 *
 * @param name Its name in that folder, as "stage".
 * @return Its name under shaderPath(), as "editor/stage".
 */
std::string editorProgram(std::string_view name);

} // namespace Vkm::Engine
