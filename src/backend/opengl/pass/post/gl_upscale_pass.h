#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "storage/gl_target.h"

namespace Vkm::Engine {

/**
 * @brief Widens a scene rendered smaller than the viewport into the window: EASU upscales it, then RCAS sharpens and dithers it (Lottes 2021; shaders/opengl/post/upscale, under its MIT notice).
 */
class GLUpscalePass : public GLPass {
    public:
        static constexpr float RCAS_ATTENUATION = 0.25f;  ///< How far RCAS stays under its sharpest, in stops; its sharpness, 2^-this, is RCAS_SHARPNESS in the shaders.

    public:
        GLUpscalePass();
        ~GLUpscalePass() override;

        GLUpscalePass(const GLUpscalePass& other) = delete;
        GLUpscalePass& operator=(const GLUpscalePass& other) = delete;

        GLUpscalePass(GLUpscalePass && other) = delete;
        GLUpscalePass& operator=(GLUpscalePass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::Shader m_easu;
        Vkm::OpenGL::Shader m_rcas;
        GLTarget            m_scaled{GLTarget::Layout::Color, GL_RGB10_A2};  ///< EASU's output at the viewport's size, display-encoded: ten bits keep RCAS's input unbanded.
};

} // namespace Vkm::Engine
