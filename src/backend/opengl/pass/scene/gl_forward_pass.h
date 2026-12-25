#pragma once

#include "pass/gl_pass.h"
#include "gl_forward_programs.h"
#include "frame/draw/gl_instance_batcher.h"
#include "frame/draw/gl_lit_draw.h"

namespace Vkm::Engine {

/**
 * @brief The lit forward draw of the scene: the opaque bucket against the prepass's depth, the alpha-masked bucket priming its own, then the transparent bucket back to front.
 */
class GLForwardPass : public GLPass {
    public:
        /**
         * @brief Draws with @p programs, which it borrows.
         *
         * @param programs The backend's forward programs; outlive this.
         */
        explicit GLForwardPass(GLForwardPrograms& programs);
        ~GLForwardPass() override;

        GLForwardPass(const GLForwardPass& other) = delete;
        GLForwardPass& operator=(const GLForwardPass& other) = delete;

        GLForwardPass(GLForwardPass && other) = delete;
        GLForwardPass& operator=(GLForwardPass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /// The opaque bucket, batched once a frame (GLFrameContext::opaqueBatch), with its baked runs and its water on its grids.
        void drawOpaque(GLFrameContext& ctx, LitInputs lit);

        /// The alpha-masked bucket, priming its own depth: anti-aliased cutout edges under MSAA, a hard cutout at 1 sample.
        void drawCutouts(GLFrameContext& ctx, LitInputs lit);

        /// The transparent bucket, back to front and blended over the opaque scene, which it may refract.
        void drawTransparent(GLFrameContext& ctx, LitInputs lit);

        /**
         * @brief The Wireframe view's lines: the opaque and alpha-masked draws again, as lines.
         *
         * @param ctx For the batches.
         * @param lit The frame's inputs.
         */
        void drawWireframe(GLFrameContext& ctx, LitInputs lit);

    private:
        GLForwardPrograms& m_programs;
        GLInstanceBatcher  m_batcher;
};

} // namespace Vkm::Engine
