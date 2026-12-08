#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "vkm_opengl/buffer/readback_buffer.h"
#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "core/frame/arrival/render_readiness.h"
#include "core/frame_job.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_baked_from.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_capture_settle.h"
#include "storage/light/gl_irradiance_volume.h"
#include "system/render/data/irradiance_volume_data.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

class GLIBL;
class GLSceneCapture;
struct LightData;

/**
 * @brief Bakes an irradiance volume, and lights it again when the lights or the sky change.
 *
 * What lights it is in docs/render/lighting-inside.md, "What a capture is lit by".
 *
 * A bake captures what each grid probe sees as surfels, not light (shaders/opengl/offline/irradiance/surfel.glsl), into the probe's tile of an atlas on the GPU. A compute pass (shaders/opengl/offline/irradiance/relight) lights the surfels and projects them to SH-L1, BOUNCES gathers, so a change of light never draws the scene again. The first gather judges each probe: one seeing the backs of surfaces over more than BACKFACE_LIMIT of its sphere is inside geometry, and a blend of its trusted neighbors replaces it after every gather (probeFillWeights). A volume with no trusted probe is not marked ready, and the global IBL stands in. The frame reads the last grid until a bake or a relight trades its own in whole.
 *
 * update() decides each frame what is owed and begins it; the work is pieces of the captures' lane (next(), run()), a meter per phase. A piece binds its own camera, lights and shadow blocks, so the lane runs after the frame's draw. Owns the programs, the atlas and the scratch grids, so construct it where a GL context is current.
 */
class GLIrradianceBaker {
    public:
        static constexpr int FACE_SIZE = 16;  ///< Per-face surfel resolution.

        // The words of the relight's light list, as shaders/opengl/offline/irradiance/relight reads them (RELIGHT_* there): each list a count and where it begins, for the directional lights, for those reaching out of the box, then one a cell.
        static constexpr int RELIGHT_DIRECTIONAL_HEAD = 0;
        static constexpr int RELIGHT_OUTSIDE_HEAD     = 2;
        static constexpr int RELIGHT_CELL_HEADS       = 4;

        static constexpr int BOUNCES = 6;  ///< Gathers per lighting: the most times light reaching a probe has bounced off a surface.

        /**
         * @brief Compile the relight and fill programs, capturing through @p capture into @p volume, lit by @p ibl.
         *
         * @param capture Shared scene capture, owned by the backend and outliving this baker.
         * @param volume  The grid the frame reads, which a finished relight trades its own for (GLIrradianceVolume::swapGrid()); the backend's, outliving this baker.
         * @param ibl     The baked sky: lights the surfels and fills the background; the backend's, outliving this baker.
         */
        GLIrradianceBaker(GLSceneCapture& capture, GLIrradianceVolume& volume, const GLIBL& ibl);
        ~GLIrradianceBaker();

        GLIrradianceBaker(const GLIrradianceBaker& other) = delete;
        GLIrradianceBaker& operator=(const GLIrradianceBaker& other) = delete;

        GLIrradianceBaker(GLIrradianceBaker && other) = delete;
        GLIrradianceBaker& operator=(GLIrradianceBaker && other) = delete;

    public:
        /**
         * @brief At frame end, begin baking the view's volume when it needs a bake, and make a relight due when its light changed.
         *
         * In play a first bake waits for the assets of its region and of what shades it, and a re-bake for its change to rest (CaptureSettle). Behind the loading screen it begins only what arrive() asked for.
         *
         * @param frame    The frame; one with no volume frees what the last one's bakes drew with.
         * @param lighting What lights every capture alike; its lights and its shade are unread.
         */
        void update(const GLBakeFrame& frame, const CaptureLighting& lighting);

        /**
         * @brief The next piece of the bake or the relight under way, or of the relight due; none while the first gather's verdicts are on their way back, or nothing is due.
         *
         * @param frame The frame update() saw.
         */
        std::optional<FrameJob::Piece> next(const GLBakeFrame& frame);

        /**
         * @brief Take next()'s piece: probes captured, up to @p most, or a target, a gather or the repair whole.
         *
         * @param frame The frame update() saw: the geometry and lights captured and gathered under, and what the pieces draw through.
         * @param most  The units of its meter the piece may take.
         * @return The units it took.
         */
        uint64_t run(const GLBakeFrame& frame, uint64_t most);

        /**
         * @brief Forget what the volume was baked from, with any bake or relight under way, and stop showing the volume until it is baked again.
         *
         * For a replaced world: the same box and grid, a different scene, which is owed nothing until arrive().
         */
        void invalidate();

        /**
         * @brief Use once each program a bake runs: capture a probe at @p frame's eye, take its first gather and a repair of none, then free what that drew.
         *
         * Run before the first bake, whose scratch it draws with (GLStandIns).
         *
         * @param frame The frame: the objects the probe captures and the lights it gathers, its view's casting none, so no sun's map is made.
         */
        void warm(const GLBakeFrame& frame);

        /// Ask for what the volume lacks of the world that came up behind the loading screen, as the next update() finds it: a bake if its bake is of another world or still under way, else a relight if its light is of another.
        void arrive() { m_due = ArrivalDue::Asked; }

        /// How much is left of what arrive() asked for, in progress()'s units; 0 once it is done.
        uint32_t arrivalLeft() const;

        /**
         * @brief How far the volume's work has come, for RenderReadiness.
         *
         * A bake counts while it is under way or due. A relight counts only while the loading screen waits for it, as under a moving light one is always under way.
         *
         * @return A bake's probes captured, then its gathers, the first judging the probes; or a relight's gathers.
         */
        RenderReadiness progress() const;

        /// Whether no bake or relight is under way, due, or waiting for a change to rest; true with no volume.
        bool resting() const;

    private:
        // The meters of the job's pieces (FrameJob::Piece::meter), each counted in probes but the last.
        static constexpr uint8_t CAPTURE_METER = 0;  ///< Probes captured, as many a piece as it may take.
        static constexpr uint8_t GATHER_METER  = 1;  ///< A bake's gather, every probe.
        static constexpr uint8_t REPAIR_METER  = 2;  ///< The first gather's verdicts recorded and its grid repaired, every probe.
        static constexpr uint8_t RELIGHT_METER = 3;  ///< A relight's gather, every probe.
        static constexpr uint8_t MAKE_METER    = 4;  ///< Bytes of a target made, whole.

        /// Where a bake is.
        enum class Bake : uint8_t {
            None,       ///< No bake is under way.
            Capturing,  ///< Its targets made, then its probes' surfels.
            Judging,    ///< Its first gather's verdicts on their way back.
            Lighting,   ///< Its gathers after the first.
        };

        /// What the baker draws into besides the grid shown, sized by the bake's grid and kept between bakes, but for the depth.
        enum class Target : uint8_t {
            Grids,     ///< m_scratch, all a relight may lack: the grid it traded for the one shown may be of another size.
            Verdicts,  ///< m_verdicts and m_verdictsBack.
            Atlas,     ///< m_atlas.
            Depth,     ///< m_captureDepth, made for the captures and let go of after them.
        };

        /// Everything a bake depends on but the light: its box, its grid and the fixed world in its region.
        struct Signature {
            glm::vec3 center{0.0f};
            glm::vec3 halfExtents{0.0f};
            uint32_t  resolutionX = 0, resolutionY = 0, resolutionZ = 0;
            uint64_t  fixed       = 0;  ///< GLFixedWorld::digest of its region.

            bool operator==(const Signature& other) const {
                return center      == other.center
                    && halfExtents == other.halfExtents
                    && resolutionX == other.resolutionX
                    && resolutionY == other.resolutionY
                    && resolutionZ == other.resolutionZ
                    && fixed       == other.fixed;
            }
        };

    private:
        /**
         * @brief Start a bake of @p data: its first pieces make the targets it lacks (unmade()), the next fill the atlas (capture()).
         *
         * What the volume shows stays until the bake trades its grid in.
         *
         * @param data The volume's world box + grid resolution, kept for the captures.
         */
        void beginBake(const IrradianceVolumeData& data);

        /// Whether the baker's next piece is a relight's gather, with no bake under way: one is under way or due, and the grid shown is a bake's, whose surfels the atlas still holds.
        bool relights() const { return m_volume.isReady() && (relighting() || m_relightDue); }

        /**
         * @brief Whether the volume as last seen is to be baked in play: never baked, or of something else and at rest since.
         *
         * False with no volume.
         */
        bool needsBake() const;

        /**
         * @brief Capture the bake's next probes, @p most at the most.
         *
         * @param frame The frame: the geometry and lights to capture, and what the captures draw through.
         * @param most  The probes it may capture.
         * @return The probes captured.
         */
        uint64_t capture(const GLBakeFrame& frame, uint64_t most);

        /// Take the bake's first gather, once its last probe is in, under @p frame's lights, and send its verdicts back through a fence (Bake::Judging), so the frame does not wait for them.
        void firstGather(const GLBakeFrame& frame);

        /// Clear probe @p cell's tile and capture the probe into it, the atlas's framebuffer bound.
        void captureProbe(uint32_t cell);

        /// Record the repair the first gather's verdicts call for, now they are back, repair that gather, and go on to the bake's other gathers (Bake::Lighting); with no probe trusted, leave the volume unbaked and end the bake.
        void judge();

        /**
         * @brief Take the next gather, under @p frame's lights and the sky as they are now, starting a relight when none is under way.
         *
         * Each gathers into the baker's own grids, repaired by the bake's verdicts. After the last the result is traded into the volume whole, and a bake's marks it baked. A relight keeps the volume's bakeId().
         *
         * @param frame The frame: its lights and the shadowed sun's casters, and what they draw through.
         */
        void gatherNext(const GLBakeFrame& frame);

        /// Free the atlas and every grid once the scene has no volume: one added again bakes anew.
        void release();

        /// Whether a relight, or a bake's lighting, has gathers left to take.
        bool relighting() const { return m_nextBounce > 0; }

        /// The first target missing or not of the size the last bake begun needs, for the next piece to make; none once all fit.
        std::optional<Target> unmade() const;

        /// What @p target takes at that size.
        uint64_t bytesOf(Target target) const;

        /// Make @p target at that size, in place of what there was.
        void make(Target target);

        /// The surfel atlas's width and height, and its captures' depth's: a tile a probe, m_tilesPerRow a row.
        glm::uvec2 atlasSize() const;

        /**
         * @brief Light every probe once into gather @p bounce's grid, the surfels inside the box by the grid the gather before made.
         *
         * Each probe's verdict rides in sh0's alpha. The grids alternate, gather 0 in the first.
         *
         * @param bounce Which gather: the first lights the surfels inside the box by nothing.
         * @param data   The volume's world box + grid resolution.
         */
        void gather(int bounce, const IrradianceVolumeData& data);

        /**
         * @brief Replace @p grid's refused probes by the bake's blends of trusted ones.
         *
         * @param grid A gather's grid.
         */
        void repair(GLIrradianceVolume& grid);

        /**
         * @brief Fill @p targets of @p grid's probes from @p fills, as probeFillWeights weighs them.
         *
         * @param grid    A gather's grid.
         * @param targets The probes filled; a group runs for none too.
         * @param fills   Their sources and weights, as shaders/opengl/offline/irradiance/fill reads them.
         */
        void fill(GLIrradianceVolume& grid, uint32_t targets, const Vkm::OpenGL::BufferSpan& fills);

        /**
         * @brief List, per probe cell, the lights whose reach meets it, and bind the lists.
         *
         * A surfel reads the directional lights and the lights listed for its cell, or, outside the box, those reaching out of it. The lists hold indices into the capture's light upload, in order, and a cell keeps every light that reaches it.
         *
         * @param frame The frame: its lights, and the streaming memory that carries the lists, which a relight under a moving sun makes every frame.
         * @param data  The volume's world box + grid resolution.
         */
        void listLights(const GLBakeFrame& frame, const IrradianceVolumeData& data);

        /// Sort @p lights by what of the volume they reach: the directional ones, those reaching out of its box, and each cell another's sphere meets (m_cellLights).
        void sortLights(const std::vector<LightData>& lights, const IrradianceVolumeData& data);

        /// Add a (cell, @p index) to m_cellLights for each of @p data's cells @p light's sphere meets.
        void addCellLights(const LightData& light, uint32_t index, const IrradianceVolumeData& data);

        /// Pack sortLights()' lists into m_lightWords as the relight reads them: the heads, then the lists, a cell's by light order.
        void packLights(uint32_t cells);

        /**
         * @brief Record the repair the first gather's verdicts call for, now they are back.
         *
         * @param data The volume's grid resolution.
         * @return How many probes were refused.
         */
        uint32_t recordRepair(const IrradianceVolumeData& data);

    private:
        Vkm::OpenGL::ComputeShader m_relight;  ///< Surfels -> SH-L1 coefficients + the probe's verdict.
        Vkm::OpenGL::ComputeShader m_fill;     ///< Refused probes -> blends of trusted ones.

        std::unique_ptr<Vkm::OpenGL::Texture> m_atlas;             ///< Every probe's surfels, a tile each.
        std::unique_ptr<Vkm::OpenGL::Texture> m_captureDepth;      ///< The depth its captures draw with, as large, while they are under way.
        Vkm::OpenGL::FrameBuffer              m_fbo{"irradiance_baker.fbo"};
        uint32_t                              m_tilesPerRow = 0;   ///< Probe tiles across the atlas.

        IrradianceVolumeData m_baking;                 ///< The box and grid of the bake under way, or of the last, which the atlas holds and a relight lights.
        uint32_t             m_cells    = 0;           ///< Its probes.
        uint32_t             m_captured = 0;           ///< Of them, captured.
        Bake                 m_bake     = Bake::None;

        std::unique_ptr<Vkm::OpenGL::Buffer>         m_verdicts;            ///< Each probe's last verdict, 1 trusted (VerdictBlock).
        std::unique_ptr<Vkm::OpenGL::ReadbackBuffer> m_verdictsBack;        ///< The first gather's, on their way to the CPU.
        bool                                         m_verdictsIn = false;  ///< Whether they have landed, kept as ReadbackBuffer::arrived() says so once and the repair may run frames later.

        std::unique_ptr<Vkm::OpenGL::Buffer> m_repair;       ///< probeFillWeights, as the fill reads it.
        uint32_t                             m_refused = 0;  ///< Probes the repair fills.

        std::vector<uint32_t>                      m_lightWords;   ///< As listLights() last built them.
        std::vector<uint32_t>                      m_directional;  ///< listLights() scratch, kept.
        std::vector<uint32_t>                      m_outside;
        std::vector<std::pair<uint32_t, uint32_t>> m_cellLights;   ///< (cell, light) a sphere meets.
        std::vector<uint32_t>                      m_cellFill;     ///< Per cell, lights written.

        GLIrradianceVolume m_scratch[2];      ///< The gathers' grids, in turn: the last becomes the frame's.
        int                m_nextBounce = 0;  ///< The next gather; 0 when none is under way.

        bool                     m_asked      = false;             ///< Whether the last frame's world has a volume.
        BakedFrom<Signature>     m_bakedFrom;                      ///< What the last bake begun is made from.
        CaptureSettle<Signature> m_wanted;                         ///< What the frames would bake the volume from.
        FollowedLight            m_light;                          ///< The last bake or relight begun's.
        bool                     m_relightDue = false;             ///< Whether that changed since the last bake or relight began.
        ArrivalDue               m_due        = ArrivalDue::None;  ///< What the world that came up behind the loading screen is owed.

        GLSceneCapture&     m_capture;  ///< Scene -> the surfel tiles; its shadowed sun's map lights them.
        GLIrradianceVolume& m_volume;   ///< The grid the frame reads, the backend's.
        const GLIBL&        m_ibl;      ///< The sky the surfels are lit by and see.
};

} // namespace Vkm::Engine
