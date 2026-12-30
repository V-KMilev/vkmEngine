#pragma once

#include "pass/gl_pass.h"
#include "gl_forward_programs.h"
#include "frame/draw/gl_instance_batcher.h"
#include "frame/draw/gl_lit_draw.h"

namespace Vkm::Engine {

/**
 * @brief The lit forward draw of the scene's buckets, in two passes, as what lies behind a see-through surface is drawn between them.
 */
class GLForwardPass : public GLPass {
    public:
        /// Which buckets a pass draws.
        enum class Buckets {
            Solid,        ///< The opaque bucket against the prepass's depth, then the alpha-masked one priming its own.
            Transparent,  ///< What can be seen through, back to front.
        };

    public:
        /**
         * @brief Draws @p buckets with @p programs, which it borrows.
         *
         * @param buckets  What it draws.
         * @param programs The backend's forward programs; outlive this.
         */
        GLForwardPass(Buckets buckets, GLForwardPrograms& programs);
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
        const Buckets      m_buckets;
        GLForwardPrograms& m_programs;
        GLInstanceBatcher  m_batcher;
};

} // namespace Vkm::Engine
