#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Projected decals, alpha-blended onto the surface inside each decal's box and lit as that surface is.
 */
class GLDecalPass : public GLPass {
    public:
        GLDecalPass();
        ~GLDecalPass() override;

        GLDecalPass(const GLDecalPass& other) = delete;
        GLDecalPass& operator=(const GLDecalPass& other) = delete;

        GLDecalPass(GLDecalPass && other) = delete;
        GLDecalPass& operator=(GLDecalPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::Shader m_shader;
};

} // namespace Vkm::Engine
