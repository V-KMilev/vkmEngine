#pragma once

#include <string>

#include "vkm_opengl/shader/shader_sources.h"

namespace Vkm::Engine {

/**
 * @brief The engine constants every shader stage is compiled with, written as GLSL, which cannot see a C++ header.
 *
 * The GPU tests set the same sources, so they compile the shipped shaders as the backend does.
 *
 * @return GLSL declarations, to sit under the `#version` line.
 */
std::string shaderConstants();

/// Where vkmOpenGL reads the programs from: shaderPath() as the root, its include folder, and shaderConstants() before every stage.
Vkm::OpenGL::ShaderSources shaderSources();

} // namespace Vkm::Engine
