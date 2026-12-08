#include "frame/light/gl_shadow_programs.h"

namespace Vkm::Engine {

GLShadowPrograms::GLShadowPrograms()
    : m_programs{
        Vkm::OpenGL::Shader("scene/shadow"),
        Vkm::OpenGL::Shader("scene/shadow", {"SKINNED"}),
        Vkm::OpenGL::Shader("scene/shadow/masked"),
        Vkm::OpenGL::Shader("scene/shadow/masked", {"SKINNED"})
    }
{}

GLShadowPrograms::~GLShadowPrograms() = default;

Vkm::OpenGL::Shader& GLShadowPrograms::program(bool cut, bool posed) {
    return m_programs[(cut ? 2 : 0) + (posed ? 1 : 0)];
}

} // namespace Vkm::Engine
