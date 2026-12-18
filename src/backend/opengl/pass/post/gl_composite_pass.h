#pragma once

#include <cstdint>

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "core/render_mode.h"
#include "io/project/render_settings.h"

namespace Vkm::Engine {

class GLShadowAtlas;

/**
 * @brief Resolves the HDR scene to the backbuffer, or below render scale 1 to the scratch at the scene's size for GLUpscalePass: tonemaps, grades through RenderSettings::gradingLut when one is set, sRGB-encodes, and dithers what goes to the backbuffer.
 */
class GLCompositePass : public GLPass {
    public:
        /// The display inputs that every draw of the composite states.
        struct Display {
            Tonemap    tonemap         = Tonemap::ACES;
            float      exposure        = 1.0f;             ///< What the scene is scaled by first: 2^EV.
            float      bloomStrength   = 0.0f;             ///< 0 without bloom.
            float      gradingStrength = 0.0f;             ///< The graded color's share; 0 with no table.
            RenderMode mode            = RenderMode::Lit;  ///< Lit is the final image, the rest debug views.
            bool       dither          = true;             ///< Off when the upscale dithers in the window.
        };

    public:
        GLCompositePass();
        ~GLCompositePass() override;

        GLCompositePass(const GLCompositePass& other) = delete;
        GLCompositePass& operator=(const GLCompositePass& other) = delete;

        GLCompositePass(GLCompositePass && other) = delete;
        GLCompositePass& operator=(GLCompositePass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

        /**
         * @brief Bind @p shader, a build of shaders/opengl/post/composite, and state @p display to it.
         *
         * @param shader  The composite program.
         * @param display Its display inputs.
         * @param atlas   The shadow atlas, read by its debug view alone.
         */
        static void bindDisplay(
            Vkm::OpenGL::Shader& shader,
            const Display& display,
            const GLShadowAtlas& atlas
        );

    private:
        /**
         * @brief Whether the strip the frame names grades it: up, of N squares N texels a side, and stored texel for texel.
         *
         * @param ctx The frame.
         * @return Whether to grade.
         */
        bool gradingUsable(const GLFrameContext& ctx);

    private:
        Vkm::OpenGL::Shader m_shader;
        uint64_t            m_gradingJudged = 0;      ///< The upload of the strip last judged.
        bool                m_gradingUsable = false;  ///< What it was judged.
};

} // namespace Vkm::Engine
