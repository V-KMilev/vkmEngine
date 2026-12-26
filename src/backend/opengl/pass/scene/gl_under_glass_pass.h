#pragma once

#include <cstdint>
#include <vector>

#include "pass/gl_pass.h"
#include "storage/gl_target.h"
#include "frame/draw/gl_instance_batcher.h"
#include "frame/gl_screen_box.h"

namespace Vkm::Engine {

class GLDepthPrepass;
class GLParticlePass;

/**
 * @brief The particles behind what can be seen through, drawn before it so that it lies over them.
 *
 * It lays the depth of the nearest see-through surface (GLFrameContext::seeThroughDepth), which parts each particle's pixels into those behind it and the rest, which GLParticlePass draws later. A frame with nothing behind such a surface draws nothing here.
 */
class GLUnderGlassPass : public GLPass {
    public:
        /**
         * @brief Draws with two of the backend's passes, which outlive this.
         *
         * @param particles Draws the particles.
         * @param prepass   Lays the surfaces' depth.
         */
        GLUnderGlassPass(GLParticlePass& particles, GLDepthPrepass& prepass);
        ~GLUnderGlassPass() override;

        GLUnderGlassPass(const GLUnderGlassPass& other) = delete;
        GLUnderGlassPass& operator=(const GLUnderGlassPass& other) = delete;

        GLUnderGlassPass(GLUnderGlassPass && other) = delete;
        GLUnderGlassPass& operator=(GLUnderGlassPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /// List in m_before the see-through objects that may stand before some particle.
        void listBefore(const GLFrameContext& ctx);

    private:
        GLParticlePass& m_particles;
        GLDepthPrepass& m_prepass;

        std::vector<GLScreenBox> m_emitters;  ///< What each emitter's particles cover, but those on the viewmodel layer.
        std::vector<uint32_t>    m_before;    ///< Indices into RenderView::objects.
        GLInstanceBatcher        m_batcher;

        GLTarget m_depth{GLTarget::Layout::Depth};  ///< Of the nearest of m_before at each pixel.
};

} // namespace Vkm::Engine
