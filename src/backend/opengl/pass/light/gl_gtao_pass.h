#pragma once

#include <vector>

#include <cstdint>

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

#include "pass/gl_pass.h"
#include "pass/light/gl_rate_cap.h"
#include "storage/gl_target.h"

namespace Vkm::Engine {

/**
 * @brief Ground-Truth Ambient Occlusion: the AO factor and the bent normal (octahedral, view space), from the prepass's depth and G-buffer.
 */
class GLGTAOPass : public GLPass {
    public:
        static constexpr float RADIUS           = 0.6f;  ///< Sample radius in meters; GTAO_RADIUS in the shaders.
        static constexpr float VIEWMODEL_RADIUS = 0.1f;  ///< The same on a viewmodel, whose parts are a hand's size; GTAO_VIEWMODEL_RADIUS in the shaders.
        static constexpr float INTENSITY        = 1.0f;  ///< Occlusion strength; GTAO_INTENSITY in the shaders.
        static constexpr float POWER            = 1.5f;  ///< Contrast curve; GTAO_POWER in the shaders.

    public:
        GLGTAOPass();
        ~GLGTAOPass() override;

        GLGTAOPass(const GLGTAOPass& other) = delete;
        GLGTAOPass& operator=(const GLGTAOPass& other) = delete;

        GLGTAOPass(GLGTAOPass && other) = delete;
        GLGTAOPass& operator=(GLGTAOPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /**
         * @brief Size the depth chain to the scene, full resolution down to two texels, when it is not already.
         *
         * @param width  The scene's width in pixels (RenderView::sceneWidth).
         * @param height The scene's height in pixels.
         */
        void ensureDepthMips(uint32_t width, uint32_t height);

        /// Let go of every target, as none is held while the AO is off (docs/render/gpu-memory.md).
        void release();

        /// Linearize the scene's depth into the chain's level 0 and fold each level into the next.
        void buildDepthChain(GLFrameContext& ctx);

        /// The search, at half the scene's size, into m_raw, over the chain and the G-buffer.
        void search(GLFrameContext& ctx, uint32_t halfWidth, uint32_t halfHeight);

        /// Average m_raw on its own surface into m_blurred.
        void denoise(uint32_t halfWidth, uint32_t halfHeight);

        /// Widen m_blurred to the scene's size, into m_ao.
        void upsample(uint32_t width, uint32_t height);

    private:
        Vkm::OpenGL::ComputeShader m_prefilter;  ///< The scene depth, linearized and folded into the chain.
        Vkm::OpenGL::Shader        m_shader;
        Vkm::OpenGL::ComputeShader m_denoise;    ///< The raw result, blurred on its own surface.
        Vkm::OpenGL::ComputeShader m_upsample;   ///< The blurred result, widened to the scene's size.
        GLRateCap m_cap{0.0f};      ///< In step with a moved eye; the fog's is half a draw out.
        bool      m_drawn = false;  ///< Whether a frame's target holds one to read.

        Vkm::OpenGL::Texture                  m_depthMips;    ///< Linear view depth as a mip chain.
        std::vector<Vkm::OpenGL::TextureView> m_depthLevels;  ///< Each level of m_depthMips alone.

        GLTarget m_raw{GLTarget::Layout::Color, GL_RGBA8};      ///< The search's result, half size.
        GLTarget m_blurred{GLTarget::Layout::Color, GL_RGBA8};  ///< The denoise's, half size.
        GLTarget m_ao{GLTarget::Layout::Color, GL_RGBA8};       ///< The frame's, at the scene's size: GTAO factor and octahedral bent normal, each in 0..1.
};

} // namespace Vkm::Engine
