#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Draws the frame's DebugDraw lines (RenderView::debug), smooth-edged and round-ended at their width in pixels.
 */
class GLDebugDrawPass : public GLPass {
    public:
        GLDebugDrawPass();
        ~GLDebugDrawPass() override;

        GLDebugDrawPass(const GLDebugDrawPass& other) = delete;
        GLDebugDrawPass& operator=(const GLDebugDrawPass& other) = delete;

        GLDebugDrawPass(GLDebugDrawPass && other) = delete;
        GLDebugDrawPass& operator=(GLDebugDrawPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::Shader m_shader;
};

} // namespace Vkm::Engine
