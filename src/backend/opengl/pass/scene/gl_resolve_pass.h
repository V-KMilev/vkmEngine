#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Resolves the multisample scene into the single-sample sceneHDR.
 *
 * Does nothing when MSAA is off.
 */
class GLResolvePass : public GLPass {
    public:
        enum class Scope {
            Geometry,  ///< Depth and G-buffer, after the prepass, for the screen-space passes.
            Color,     ///< The lit color and the reflection inputs, after lighting, for the post chain; depth again when alpha-masked geometry wrote it.
        };

        explicit GLResolvePass(Scope scope);
        ~GLResolvePass() override;

        GLResolvePass(const GLResolvePass& other) = delete;
        GLResolvePass& operator=(const GLResolvePass& other) = delete;

        GLResolvePass(GLResolvePass && other) = delete;
        GLResolvePass& operator=(GLResolvePass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Scope               m_scope;
        Vkm::OpenGL::Shader m_shader;  ///< The scope's own resolve program.
};

} // namespace Vkm::Engine
