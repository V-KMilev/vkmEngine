#pragma once

#include <vector>

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/texture/texture_view.h"

#include "pass/gl_pass.h"

namespace Vkm::Engine {

/**
 * @brief Thresholded bloom over the HDR scene (Jimenez 2014): a mip chain at half the scene's size, Karis-averaged down with a soft-knee first tap and added up with a 3x3 tent.
 */
class GLBloomPass : public GLPass {
    public:
        static constexpr float    STRENGTH          = 0.36f;   ///< A look: a bright area wider than the glow's reach glows by this share of its light past the threshold, pre-tonemap, at any size.
        static constexpr float    THRESHOLD         = 2.0f;    ///< On a pixel's brightest channel, after the exposure: past a sunlit white's, so only highlights, emitters and the sun glow.
        static constexpr float    KNEE              = 0.5f;    ///< Soft-knee width around the threshold.
        static constexpr float    RADIUS            = 0.005f;  ///< Upsample tent radius, fraction of frame width; BLOOM_TENT_RADIUS in the shaders.
        static constexpr uint32_t LAST_LEVEL_TEXELS = 12;      ///< The chain's last level is the smallest with this many texels or more on its shorter edge, so the glow reaches the same share of any screen within a factor of two.

    public:
        GLBloomPass();
        ~GLBloomPass() override;

        GLBloomPass(const GLBloomPass& other) = delete;
        GLBloomPass& operator=(const GLBloomPass& other) = delete;

        GLBloomPass(GLBloomPass && other) = delete;
        GLBloomPass& operator=(GLBloomPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        Vkm::OpenGL::ComputeShader   m_down;
        Vkm::OpenGL::ComputeShader   m_up;
        Vkm::OpenGL::Texture m_chain;  ///< At half the scene's size, from the first frame that blooms.
        std::vector<Vkm::OpenGL::TextureView> m_levels;  ///< Each level of m_chain alone.
};

} // namespace Vkm::Engine
