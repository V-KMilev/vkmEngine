#include "convention/gl_shader_path.h"

#include <filesystem>
#include <string_view>

#include "io/project/roots.h"

namespace Vkm::Engine {

namespace {

constexpr std::string_view BACKEND_PROGRAMS = "opengl";  ///< This backend's folder of the engine's programs.

} // namespace

std::string shaderPath() {
    return (Roots::engineRoot() / Roots::SHADERS_FOLDER / BACKEND_PROGRAMS).generic_string();
}

std::string editorProgram(std::string_view name) {
    return (std::filesystem::path(Roots::EDITOR_PROGRAMS) / name).generic_string();
}

} // namespace Vkm::Engine
