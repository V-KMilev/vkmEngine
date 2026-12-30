#pragma once

#include <cstdint>

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/texture/texture.h"

#include "pass/gl_pass.h"
#include "storage/gl_mip_chain.h"
#include "storage/gl_target.h"

namespace Vkm::Engine {

/**
 * @brief Screen-space reflections: the lit scene that a glossy pixel's ray meets replaces its probe or sky reflection.
 */
class GLReflectionPass : public GLPass {
    public:
        /// How a program takes wet ground.
        enum class Film {
            None,  ///< The scene is dry.
            Left,  ///< It is left to a trace of its own, a ray for two by two pixels.
            Alone  ///< That trace.
        };

        static constexpr float MAX_ROUGHNESS = 0.25f;  ///< Materials rougher than this reflect the probes and the sky alone. The material's own roughness decides, not what distance or ripples add.
        static constexpr float MAX_DISTANCE  = 50.0f;  ///< Trace length in meters; SSR_MAX_DISTANCE in the shaders.

    public:
        GLReflectionPass();
        ~GLReflectionPass() override;

        GLReflectionPass(const GLReflectionPass& other) = delete;
        GLReflectionPass& operator=(const GLReflectionPass& other) = delete;

        GLReflectionPass(GLReflectionPass && other) = delete;
        GLReflectionPass& operator=(GLReflectionPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /**
         * @brief March each glossy pixel's ray into the hits, then fill the color chain they read.
         *
         * @param ctx  The frame.
         * @param step Pixels a hit stands for on each axis.
         * @param film Trace wet ground on its own, a hit for two by two pixels.
         */
        void trace(GLFrameContext& ctx, int step, bool film);

        /// What each hit of wet ground shows, from the filled chain.
        void drawStreaks(GLFrameContext& ctx);

        /**
         * @brief Make the targets, the color chain and the trace target sized to the scene.
         *
         * @param width  The scene's width in pixels.
         * @param height The scene's height in pixels.
         * @param step   Pixels a hit stands for on each axis: 1, or 2 at half resolution.
         * @param film   With the targets of wet ground.
         */
        void ensureTargets(uint32_t width, uint32_t height, uint32_t step, bool film);

        /// Let go of every target, as none is held while the reflections are off (docs/render/gpu-memory.md).
        void release();

    private:
        Vkm::OpenGL::ComputeShader m_downsample;  ///< Each chain level from the one before, or the scene.
        Vkm::OpenGL::Shader        m_trace;       ///< Ray march, a hit a pixel or a 2x2 block.
        Vkm::OpenGL::Shader        m_streak;      ///< Hits of wet ground and the chain -> what each shows.
        Vkm::OpenGL::Shader        m_resolve;     ///< Hits and the chain -> the scene with its reflections.

        GLMipChain           m_chain{"reflection_chain", GL_RGBA16F, GL_LINEAR_MIPMAP_LINEAR, 2};  ///< The lit scene, filtered down from half size: level 0 of what a hit reads is the lit scene itself.
        Vkm::OpenGL::Texture m_found;                                                              ///< One texel: whether this frame's trace met anything.

        GLTarget m_resolved{GLTarget::Layout::Color};         ///< The lit scene with the traced reflections in: the scene the later passes take.
        GLTarget m_hits{GLTarget::Layout::Color, GL_RGBA16};  ///< Per pixel: hit uv, trust, and chain level as a fraction of the last. Unorm 16-bit: a half float's uv past 0.5 steps by nearly a pixel on a wide screen.
        GLTarget m_filmHits{GLTarget::Layout::Color, GL_RGBA16};  ///< The same per two by two pixels, of wet ground: none in a dry scene.
        GLTarget m_streaks{GLTarget::Layout::Color, GL_RGBA16F};  ///< What those hits show, times their trust, and the trust.
};

} // namespace Vkm::Engine
