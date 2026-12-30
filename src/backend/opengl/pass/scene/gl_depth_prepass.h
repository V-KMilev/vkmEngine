#pragma once

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "frame/draw/gl_instance_batcher.h"
#include "frame/draw/gl_occlusion_cull.h"

namespace Vkm::Engine {

/**
 * @brief Clears the scene target and lays down the opaque batch's depth and the G-buffer's view normal, which the forward pass tests with GLDepth::EYE_TEST_EQUAL.
 *
 * Each program must compute gl_Position as its forward program does.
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

        /**
         * @brief Lay the depth of the see-through objects of @p batch into the bound target, the nearest of each pixel.
         *
         * @param ctx   The frame.
         * @param batch Built this frame.
         */
        void layDepth(GLFrameContext& ctx, const GLInstanceBatcher& batch);

    private:
        /// Bind the depth test, the culling and what the programs read.
        void bindInputs(GLFrameContext& ctx);

        /**
         * @brief Bind each of @p batch's draws' program, and submit it.
         *
         * @param ctx   The frame.
         * @param batch What is drawn.
         * @param cull  The cull that ran over the batch, or null to draw it whole.
         * @param set   Which of the cull's lists.
         */
        void drawBatch(
            GLFrameContext& ctx,
            const GLInstanceBatcher& batch,
            const GLOcclusionCull* cull,
            GLOcclusionCull::Set set
        );

        /// Lay the depth of the frame's water grids (GLWater::grids).
        void drawGrids(GLFrameContext& ctx);

        /// Lay the depth of the snow that lies deep, after all that reads the water's maps: its own takes their unit.
        void drawSnow(GLFrameContext& ctx);

    private:
        Vkm::OpenGL::Shader m_shader;         ///< Static geometry.
        Vkm::OpenGL::Shader m_skinnedShader;  ///< Skinned, posed by the frame's palette.
        Vkm::OpenGL::Shader m_waterShader;    ///< Water, which the sea's waves move.
};

} // namespace Vkm::Engine
