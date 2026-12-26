#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_platform/threading/thread_pool.h"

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
 *
 * prepare() sorts the particles on the pool while the earlier passes draw, and the frame's first draw waits for that work. Where some lie behind a see-through surface, they are drawn in two parts, one before the surface and one after it (GLUnderGlassPass).
 */
class GLParticlePass : public GLPass {
    public:
        /// Which of the particles' fragments a draw shows, by the nearest see-through surface at each (GLFrameContext::seeThroughDepth).
        enum class Shown {
            All,     ///< Every one: no surface was laid.
            Behind,  ///< Those farther than the surface, which is drawn over them.
            Before,  ///< The rest.
        };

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
        /**
         * @brief Start sorting @p view's particles on the pool, for the frame's first draw to wait for.
         *
         * With no particle, nothing goes to the pool.
         *
         * @param view        Read by the workers until execute(), so it must not change before then.
         * @param choosesSize Whether this draw chooses the alpha particles' size. The stand-ins leave the eye's choice alone.
         */
        void prepare(const RenderView& view, bool choosesSize);

        /// Draw into the scene what lies behind the nearest see-through surface, before the surfaces are drawn; execute() then draws the rest.
        void drawBehind(GLFrameContext& ctx);

        void execute(GLFrameContext& ctx) override;

    private:
        /**
         * @brief One sorted particle's or strip's place in the far-to-near order.
         */
        struct DepthOrder {
            float    depth = 0.0f;  ///< View depth, the sort key: the quads face the view plane.
            uint32_t index = 0;     ///< Its place in the unsorted list.
        };

        /// Billboards in a row that show the same texture and normal map, so that one call draws them.
        struct Run {
            uint32_t first     = 0;     ///< Its first billboard's place in the draw order.
            uint32_t count     = 0;
            float    texture   = 0.0f;  ///< ParticleData::params.z.
            float    normalMap = 0.0f;  ///< ParticleData::uvNext.w.
        };

        /// One blend's particles in the order they draw.
        struct Ordered {
            std::vector<ParticleData>  billboards;  ///< In draw order.
            std::vector<Run>           runs;        ///< Every billboard, in draw order.
            std::vector<ParticleStrip> strips;      ///< In draw order.
            std::vector<DepthOrder>    byDepth;     ///< The sort's keys.
            std::vector<uint32_t>      byKey;       ///< The sort's indices.
            Vkm::OpenGL::BufferSpan    instances;   ///< The billboards in the frame's stream, once upload() ran.
        };

        /// The batch's task, which orders the blend whose index it is given.
        struct OrderTask {
            GLParticlePass* self;

            void operator()(size_t blend) const { self->prepareBlend(static_cast<ParticleBlend>(blend)); }
        };

    private:
        /// Order @p blend's particles into m_ordered, on any worker.
        void prepareBlend(ParticleBlend blend);

        /**
         * @brief Choose this frame's size for the alpha particles, with hysteresis and a hold.
         *
         * @param view  The frame: its camera and scene size.
         * @param alpha The alpha billboards it draws.
         */
        void chooseSize(const RenderView& view, const std::vector<ParticleData>& alpha);

        /**
         * @brief Draw the frame's particles, each blend in turn.
         *
         * The frame's first draw copies the depth and sends the particles up, for the second to read again.
         *
         * @param ctx   The frame.
         * @param scene What they are drawn into: the scene as the passes so far left it.
         * @param shown Which of their fragments.
         */
        void draw(GLFrameContext& ctx, GLTarget& scene, Shown shown);

        /**
         * @brief Draw the alpha particles at full size, or at half resolution and then over the scene while chooseSize says so; the stand-ins, both ways.
         *
         * @param ctx   The frame, with the programs, lights and shadows bound, and m_depthCopy holding the scene's depth.
         * @param scene As draw() takes it.
         */
        void drawAlpha(GLFrameContext& ctx, GLTarget& scene);

        /// Copy @p scene's depth into m_depthCopy where the particles read it.
        void copyDepth(GLFrameContext& ctx, const GLTarget& scene);

        /// Send the billboards and the strips' points up.
        void upload(GLFrameContext& ctx);

        /// Draw what bends @p scene, over a copy of it as the other particles left it.
        void drawBends(GLFrameContext& ctx, GLTarget& scene);

        /**
         * @brief Fill @p order with @p count indices, far to near from @p eye, a tie in the order it came.
         *
         * @tparam PositionOf Callable taking an index and returning a world position.
         * @param order      Receives the sorted indices.
         * @param eye        The eye they are sorted from.
         * @param count      How many there are to sort.
         * @param positionOf Where the one at an index sits, in world space.
         */
        template <typename PositionOf>
        static void orderByDepth(
            std::vector<DepthOrder>& order,
            const CameraData& eye,
            uint32_t count,
            PositionOf&& positionOf
        );

        /**
         * @brief Fill @p order with @p count indices by key, a tie in the order it came.
         *
         * @tparam KeyOf Callable taking an index and returning a key that orders with operator<.
         * @param order Receives the sorted indices.
         * @param count How many there are to sort.
         * @param keyOf The key of the one at an index.
         */
        template <typename KeyOf>
        static void orderByKey(std::vector<uint32_t>& order, uint32_t count, KeyOf&& keyOf);

        /**
         * @brief Order @p particles far-to-near into @p ordered, or by texture for an order-free blend.
         *
         * @param ordered   Receives the sorted billboards, and lends its sort buffers.
         * @param eye       The eye they are sorted from.
         * @param particles The billboards of one blend.
         * @param byDepth   Far to near; otherwise grouped by texture.
         */
        static void sortBillboards(
            Ordered& ordered,
            const CameraData& eye,
            const std::vector<ParticleData>& particles,
            bool byDepth
        );

        /// Cut @p ordered's billboards into its runs.
        static void listRuns(Ordered& ordered);

        /**
         * @brief Order @p strips into @p ordered: far to near by each one's head, or by texture.
         *
         * @param ordered Receives the sorted strips, and lends its sort buffers.
         * @param eye     The eye they are sorted from.
         * @param strips  The strips of one blend.
         * @param points  Every strip's points.
         * @param byDepth Far to near; otherwise grouped by texture.
         */
        static void sortStrips(
            Ordered& ordered,
            const CameraData& eye,
            const std::vector<ParticleStrip>& strips,
            const std::vector<StripPoint>& points,
            bool byDepth
        );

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
         * @brief Draw the billboards of @p ordered, an instanced quad call a run.
         *
         * @param ctx     The frame: its attribute-less VAO and the textures.
         * @param ordered One blend's billboards and their runs.
         */
        void drawBillboards(GLFrameContext& ctx, const Ordered& ordered);

        /**
         * @brief Draw @p strips, a triangle strip each, a multi-draw for each run of one texture.
         *
         * @param ctx    The frame: its camera and the textures.
         * @param strips The strips of one blend, in draw order.
         */
        void drawStrips(GLFrameContext& ctx, const std::vector<ParticleStrip>& strips);

        /**
         * @brief Draw one blend, as m_ordered holds it: its billboards, then its strips.
         *
         * @param ctx   The frame: its camera.
         * @param blend Which blend: the shaders' u_blend.
         */
        void drawBlend(GLFrameContext& ctx, ParticleBlend blend);

    private:
        Vkm::OpenGL::Shader m_shader;  ///< Billboards (shaders/opengl/scene/particle).
        Vkm::OpenGL::Shader m_strip;   ///< Trails (shaders/opengl/scene/particle/strip).

        std::array<Ordered, RenderView::SceneLists::PARTICLE_BLENDS> m_ordered;  ///< Indexed by ParticleBlend, written by the batch.

        Vkm::OpenGL::BufferSpan m_stripPoints;  ///< Every strip's points in the frame's stream.

        std::vector<uint32_t> m_firsts;  ///< A strip run's first vertices, for one multi-draw.
        std::vector<uint32_t> m_counts;  ///< And its vertex counts.

        GLTarget m_depthCopy{GLTarget::Layout::Depth};  ///< The scene's depth, copied for the particles to fade on.

        GLTarget m_half{GLTarget::Layout::ColorDepth};  ///< The alpha particles at half resolution, over the nearest of each block of the scene's depth.
        GLTarget m_halfDepthCopy{GLTarget::Layout::Depth};

        Vkm::OpenGL::Shader m_halfDepth;   ///< The scene's depth into m_half (shaders/opengl/scene/particle/half_depth).
        Vkm::OpenGL::Shader m_composite;   ///< m_half over the scene (shaders/opengl/scene/particle/composite).
        GLCamera            m_halfCamera;  ///< The frame's camera at m_half's size.

        bool     m_halfSize     = false;                   ///< Whether the alpha particles draw at half resolution.
        uint32_t m_sizeHeld     = RESOLUTION_HOLD_FRAMES;  ///< Frames m_halfSize has held, up to RESOLUTION_HOLD_FRAMES.
        float    m_bendDistance = 0.0f;                    ///< How far round the distortions the scene is read, as a share of its height.

        const RenderView* m_preparing   = nullptr;  ///< The view prepare() handed the batch, until its execute(); null when none is.
        bool              m_choosesSize = false;
        OrderTask         m_orderTask{this};
        Platform::Batch   m_ordering{m_orderTask};  ///< Last, so that its work ends before what it writes goes.
};

} // namespace Vkm::Engine
