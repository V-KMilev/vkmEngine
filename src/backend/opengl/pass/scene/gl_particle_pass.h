#pragma once

#include <cstdint>
#include <vector>

#include "vkm_opengl/shader/shader.h"

#include "pass/gl_pass.h"
#include "storage/gl_target.h"
#include "frame/gl_camera.h"

#include "ecs/component/effect/particle_emitter.h"
#include "core/frame/camera_data.h"
#include "system/render/data/particle_data.h"
#include "system/render/render_view.h"

namespace Vkm::Engine {

/**
 * @brief Draws the frame's particles: billboards and strips, each blend in turn.
 */
class GLParticlePass : public GLPass {
    public:
        static constexpr float HALF_RESOLUTION_COVER = 3.0f;  ///< How many times over the alpha billboards in view, each as a square of its width, must cover the scene to draw at half resolution.

        static constexpr float FULL_RESOLUTION_COVER = 2.0f;  ///< Cover under which they draw at full size again, below HALF_RESOLUTION_COVER so the size does not flip frame to frame.

        static constexpr uint32_t RESOLUTION_HOLD_FRAMES = 8;  ///< Frames a choice of size holds at least before it may change again.

        static constexpr float BEND_REACH = 2.0f;  ///< The longest bend, as a share of the screen's height; the shaders' PARTICLE_BEND_REACH, and how far around a distortion the scene is copied.

    public:
        GLParticlePass();
        ~GLParticlePass() override;

        GLParticlePass(const GLParticlePass& other) = delete;
        GLParticlePass& operator=(const GLParticlePass& other) = delete;

        GLParticlePass(GLParticlePass && other) = delete;
        GLParticlePass& operator=(GLParticlePass && other) = delete;

    public:
        void execute(GLFrameContext& ctx) override;

    private:
        /**
         * @brief One sorted particle's or strip's place in the far-to-near order.
         */
        struct DepthOrder {
            float    depth = 0.0f;  ///< View depth, the sort key: the quads face the view plane.
            uint32_t index = 0;     ///< Its place in the unsorted list.
        };

    private:
        /**
         * @brief Choose this frame's size for the alpha particles, with hysteresis and a hold.
         *
         * @param view  The frame: its camera and scene size.
         * @param alpha The alpha billboards it draws.
         */
        void chooseSize(const RenderView& view, const std::vector<ParticleData>& alpha);

        /**
         * @brief Draw the alpha particles: at half resolution and then over the scene while chooseSize says so, and for the stand-ins; else at full size.
         *
         * @param ctx   The frame, with the programs, lights and shadows bound, and m_depthCopy holding the scene's depth.
         * @param lists The particles it draws.
         */
        void drawHalf(GLFrameContext& ctx, const RenderView::SceneLists& lists);

        /// Copy the scene's depth into m_depthCopy where @p lists draw, and bind it to fade against.
        void copyDepth(GLFrameContext& ctx, const RenderView::SceneLists& lists);

        /// Draw what bends the scene, over a copy of it as the other particles left it.
        void drawBends(GLFrameContext& ctx, const RenderView::SceneLists& lists);

        /**
         * @brief Fill m_order with @p count indices, far to near from @p eye.
         *
         * @tparam PositionOf Callable taking an index and returning a world position.
         * @param eye        The eye they are sorted from.
         * @param count      How many there are to sort.
         * @param positionOf Where the one at an index sits, in world space.
         */
        template <typename PositionOf>
        void orderByDepth(const CameraData& eye, uint32_t count, PositionOf&& positionOf);

        /**
         * @brief Fill m_byKey with @p count indices by key, a tie in the order it came.
         *
         * @tparam KeyOf Callable taking an index and returning a key that orders with operator<.
         * @param count How many there are to sort.
         * @param keyOf The key of the one at an index.
         */
        template <typename KeyOf>
        void orderByKey(uint32_t count, KeyOf&& keyOf);

        /**
         * @brief Order @p particles far-to-near into m_sorted, or by texture for an order-free blend.
         *
         * @param eye       The eye they are sorted from.
         * @param particles The billboards of one blend.
         * @param byDepth   Far to near; otherwise grouped by texture.
         */
        void sortBillboards(const CameraData& eye, const std::vector<ParticleData>& particles, bool byDepth);

        /**
         * @brief Bind what a run shows, and its normal map, to @p shader, and tell it which it has.
         *
         * @param ctx       The frame: its view's texture list, and the uploads.
         * @param shader    The program drawing the run.
         * @param texture   ParticleData::params.z: 0 for none, else 1 + its place in the list.
         * @param normalMap ParticleData::uvNext.w, the same way; billboards alone read one.
         * @return False while the run's texture is still loading: the run is not drawn.
         */
        bool bindTexture(
            GLFrameContext& ctx,
            Vkm::OpenGL::Shader& shader,
            float texture,
            float normalMap = 0.0f
        );

        /**
         * @brief Upload @p batch to the instance SSBO and draw it, an instanced quad call a run.
         *
         * @param ctx   The frame: its attribute-less VAO and the textures.
         * @param batch The billboards to draw, each texture's in runs.
         */
        void drawBillboards(GLFrameContext& ctx, const std::vector<ParticleData>& batch);

        /**
         * @brief Draw @p strips, a triangle strip each, a multi-draw for each run of one texture.
         *
         * @param ctx     The frame: its camera and the textures.
         * @param strips  The strips of one blend.
         * @param points  Every strip's points, uploaded as the pass began.
         * @param byDepth Far to near, by each strip's head; otherwise grouped by texture.
         */
        void drawStrips(
            GLFrameContext& ctx,
            const std::vector<ParticleStrip>& strips,
            const std::vector<StripPoint>& points,
            bool byDepth
        );

        /**
         * @brief Draw one blend: its billboards, then its strips.
         *
         * @param ctx   The frame: its camera.
         * @param blend Which blend: the shaders' u_blend, and whether to sort by depth.
         * @param lists The particles it draws @p blend's of, unsorted, and every strip's points.
         */
        void drawBlend(GLFrameContext& ctx, ParticleBlend blend, const RenderView::SceneLists& lists);

    private:
        Vkm::OpenGL::Shader m_shader;  ///< Billboards (shaders/opengl/scene/particle).
        Vkm::OpenGL::Shader m_strip;   ///< Trails (shaders/opengl/scene/particle/strip).

        std::vector<DepthOrder>    m_order;   ///< Sort keys.
        std::vector<uint32_t>      m_byKey;   ///< orderByKey's indices.
        std::vector<ParticleData>  m_sorted;  ///< The billboards drawing, in their order.
        std::vector<ParticleStrip> m_strips;  ///< The strips drawing, in their order.
        std::vector<uint32_t>      m_firsts;  ///< A strip run's first vertices, for one multi-draw.
        std::vector<uint32_t>      m_counts;  ///< And its vertex counts.

        GLTarget m_depthCopy{GLTarget::Layout::Depth};  ///< The scene's depth, copied for the particles to fade on.

        GLTarget m_half{GLTarget::Layout::ColorDepth};  ///< The alpha particles at half resolution, over the nearest of each block of the scene's depth.
        GLTarget m_halfDepthCopy{GLTarget::Layout::Depth};

        Vkm::OpenGL::Shader m_halfDepth;   ///< The scene's depth into m_half (shaders/opengl/scene/particle/half_depth).
        Vkm::OpenGL::Shader m_composite;   ///< m_half over the scene (shaders/opengl/scene/particle/composite).
        GLCamera            m_halfCamera;  ///< The frame's camera at m_half's size.

        bool     m_halfSize = false;                   ///< Whether the alpha particles draw at half resolution.
        uint32_t m_sizeHeld = RESOLUTION_HOLD_FRAMES;  ///< Frames m_halfSize has held, up to RESOLUTION_HOLD_FRAMES.
};

} // namespace Vkm::Engine
