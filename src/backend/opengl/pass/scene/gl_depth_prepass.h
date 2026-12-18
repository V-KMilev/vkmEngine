#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "frame/draw/gl_instance_batcher.h"
#include "frame/draw/gl_occlusion_cull.h"

namespace Vkm::Engine {

/**
 * @brief Clears the scene target and lays down the opaque batch's depth and the G-buffer's view normal, which the forward pass tests with GLDepth::EYE_TEST_EQUAL. Each program must compute gl_Position as its forward program does.
 */
class GLDepthPrepass : public GLPass {
    public:
        GLDepthPrepass();
        ~GLDepthPrepass() override;

        GLDepthPrepass(const GLDepthPrepass& other) = delete;
        GLDepthPrepass& operator=(const GLDepthPrepass& other) = delete;

        GLDepthPrepass(GLDepthPrepass && other) = delete;
        GLDepthPrepass& operator=(GLDepthPrepass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /**
         * @brief Bind each of the opaque batch's draws' program, and submit it.
         *
         * @param ctx The frame.
         * @param set Which of the cull's lists, while one runs (drawOpaque).
         */
        void drawBatch(GLFrameContext& ctx, GLOcclusionCull::Set set);

        /// Lay the depth of the frame's water grids (GLWater::grids).
        void drawGrids(GLFrameContext& ctx);

    private:
        Vkm::OpenGL::Shader m_shader;         ///< Static geometry.
        Vkm::OpenGL::Shader m_skinnedShader;  ///< Skinned, posed by the frame's palette.
        Vkm::OpenGL::Shader m_waterShader;    ///< Water, which the sea's waves move.
};

} // namespace Vkm::Engine
