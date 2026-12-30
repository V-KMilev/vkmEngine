#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/block.h"

#include "base/math/aabb.h"
#include "convention/gl_bindings.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame_job.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_capture_settle.h"
#include "offline/gl_probe_baker.h"
#include "storage/light/gl_probe_array.h"

namespace Vkm::Engine {

struct RenderView;
class GLCaptureShadow;
class GLCubeConvolver;
class GLIBL;
class GLIrradianceVolume;
class GLSceneCapture;
class GLSpentTextures;

/// One probe in the ProbeBlock UBO, std140 - must match ProbeEntry in shaders/opengl/include/probes.glsl.
struct GpuProbe {
    glm::vec4 center;   ///< xyz world center, w pad
    glm::vec4 extents;  ///< xyz half-extents, w pad
    glm::vec4 params;   ///< x falloff, y layer index, zw pad
};

/// The ProbeBlock UBO, std140 - must match ProbeBlock in shaders/opengl/include/probes.glsl.
struct ProbeBlock {
    GpuProbe probes[GLProbeArray::MAX_PROBES];
};

/**
 * @brief Owns the reflection-probe GPU pipeline: arrays, baker, UBO, bake state.
 *
 * bind() runs each frame the eye sees before the passes, update() at frame end, then the bake's steps as pieces of the captures' lane (next(), run()), invalidate() when the world is replaced. Owns GL objects, so construct it where a context is current.
 */
class GLProbeManager {
    public:
        /**
         * @brief Make the arrays, with room for one probe, and the baker.
         *
         * @param capture   Scene capture the baker draws probes through; the backend's, outliving this.
         * @param shadow    The lights of the captures and what casts for them (GLProbeBaker); the backend's, outliving this.
         * @param convolver Cube convolver the baker filters them with; the backend's, outliving this.
         * @param ibl       The global environment, the captures' backdrop; the backend's, outliving this.
         * @param spent     Takes the textures the arrays let go of; the backend's, outliving this.
         */
        GLProbeManager(
            GLSceneCapture& capture,
            GLCaptureShadow& shadow,
            GLCubeConvolver& convolver,
            const GLIBL& ibl,
            GLSpentTextures& spent
        );
        ~GLProbeManager();

        GLProbeManager(const GLProbeManager& other) = delete;
        GLProbeManager& operator=(const GLProbeManager& other) = delete;

        GLProbeManager(GLProbeManager && other) = delete;
        GLProbeManager& operator=(GLProbeManager && other) = delete;

    public:
        /**
         * @brief Bind the baked probes and their layers for the frame.
         *
         * @param view Supplies the probes.
         * @return How many probes were bound.
         */
        int bind(const RenderView& view);

        /**
         * @brief At frame end, give each probe its layer and begin a bake when none is under way.
         *
         * In play a bake waits for the assets of the probe's region and of what shades it, and a re-bake for its change to rest (CaptureSettle). With none needed, a probe captured under other light is refreshed once CAPTURE_REST has passed since its last capture.
         *
         * Behind the loading screen it begins only what arrive() asked for, and leaves the arrays' shape alone.
         *
         * One probe is baked at a time, and none begins while the arrays have steps left (GLProbeArray::step()). Run after the passes: the baker rebinds the camera UBO and the lights SSBO.
         *
         * @param frame   The frame, with its probes.
         * @param volume  The baked irradiance volume at the view's box, which lights the captures; null for none.
         * @param ambient The frame's, which every capture takes alike.
         */
        void update(
            const GLBakeFrame& frame,
            const GLIrradianceVolume* volume,
            const CaptureAmbient& ambient
        );

        /**
         * @brief The next step: of the bake, else of the arrays' growth; none when there is none.
         *
         * @param frame The frame update() saw.
         */
        std::optional<FrameJob::Piece> next(const GLBakeFrame& frame) const;

        /**
         * @brief Take that step; after a bake's last step, record the bake and begin the next one owed.
         *
         * @param frame The frame update() saw: the scene captured, and what the captures draw through.
         * @param most  The units it may take. A growth copies as many whole layers as fit; the other steps take their own.
         * @return The units it took.
         */
        uint64_t run(const GLBakeFrame& frame, uint64_t most);

        /// Use once the program only a probe's bake runs (GLProbeBaker::warm()).
        void warm() { m_baker.warm(); }

        /**
         * @brief Forget every layer's bake state, forcing a re-bake, and what the last world was owed: for a world replaced by another.
         */
        void invalidate();

        /**
         * @brief Ask for what the probes of the world that came up behind the loading screen lack: the arrays in the shape they need, even smaller ones, and a bake of each probe whose capture is of another place, world or light, judged once the arrays are made.
         *
         * @param view The world's frame: its probes and the resolution they are baked at.
         */
        void arrive(const RenderView& view);

        /**
         * @brief How many of the bakes arrive() asked for are left: 1 until it is known which, 0 once done.
         *
         * A probe or a resolution asked for since is play's.
         */
        uint32_t arrivalLeft() const;

        /**
         * @brief How far the probes' bakes have come, as the last update() or step left them.
         *
         * @return One per probe in the scene, up to GLProbeArray::MAX_PROBES, done once it has a layer and is not owed a bake. A refresh counts nothing.
         */
        RenderReadiness progress() const;

        /**
         * @brief Whether no bake or refresh is under way, due, or waiting for a change to rest.
         *
         * @param volumeLight The light that the volume has now (CaptureAmbient::volumeLight). A volume lit after the last update() owes the probes a look at it.
         */
        bool resting(uint32_t volumeLight) const;

        /// Lets go of what only a bake draws into, once every bake rests (GLProbeArray::releaseCapture()).
        void releaseCapture() { m_array.releaseCapture(); }

    private:
        static constexpr uint8_t COPY_METER = GLProbeBaker::MAKE_METER + 1;  ///< The meter of layers copied into grown arrays, in their bytes; the baker's own come before it.

        /// Where a probe stands and the box it reflects.
        struct Placement {
            glm::vec3 position{0.0f};
            glm::vec3 box{0.0f};

            /// The same place: within half a texel, at the box's wall, of the finest capture (RenderSettings::PROBE_RESOLUTIONS).
            bool operator==(const Placement& other) const;

            /// Its world box.
            Math::AABB bounds() const { return {position - box, position + box}; }
        };

        /// What a probe's bake is made from: where it stands, and the fixed world in its region.
        struct Source {
            Placement placed;
            uint64_t  fixed = 0;  ///< GLFixedWorld::digest of its region.

            bool operator==(
                const Source& other
            ) const { return placed == other.placed && fixed == other.fixed; }
        };

        /// Per-layer bake state, for change-detected re-baking.
        struct BakeState {
            bool                  owned      = false;  ///< A probe in the scene has this layer.
            uint32_t              owner      = 0;      ///< That probe's entity slot.
            std::optional<Source> bakedFrom;           ///< What the layer was last baked from; none while it shows no bake.
            uint32_t              volumeBake = 0;      ///< The irradiance volume's bakeId it was lit by.
            double                captured   = 0.0;    ///< m_seconds its last capture ended at.
            FollowedLight         light;               ///< Where it was captured.
            CaptureSettle<Source> seen;                ///< What it would be made from now, so a change bakes once it settles, not every frame.
            bool                  owed       = false;  ///< Whether it is to be baked: in play as the last update() judged (outdated()), behind the loading screen as arrive() asked.
        };

        /// The bake under way: what its probe's state holds once it ends.
        struct Job {
            uint32_t        owner      = 0;      ///< The probe's entity slot.
            bool            needed     = false;  ///< A bake the probe needed, not a refresh.
            Source          from;                ///< What it was made from when the bake began; every face is captured from there.
            uint32_t        volumeBake = 0;
            CaptureLighting lighting;            ///< What lit it when the bake began.
        };

        /**
         * @brief Give every probe in @p view a cube-array layer, into m_layerOf.
         *
         * A layer belongs to a probe entity, not to its list position, which moves when a probe is destroyed. A gone probe's layer is freed; a new probe takes a free one unbaked, the nearest first (m_nearest), and behind the loading screen those the world came with before any other (arrive()). Past GLProbeArray::MAX_PROBES only the nearest have one, logged once.
         *
         * @param view Supplies the probes.
         */
        void assignLayers(const RenderView& view);

        /// The view's probe with @p layer, of its first @p n; @p n for none.
        size_t probeOf(int layer, size_t n) const;

        /**
         * @brief Begin the next bake: of the view's first probe owed one, or in play with none owed, of the one refreshed first (firstStale()).
         *
         * @param frame Supplies the probes.
         * @param n     How many of the view's probes have their layer.
         * @return Whether a bake began.
         */
        bool beginNext(const GLBakeFrame& frame, size_t n);

        /// Whether a layer's capture is of what its probe would be made from and lit by now.
        bool isCurrent(const BakeState& st) const;

        /// Whether a layer is to be captured whatever lights it: lit by another bake of the volume than the last update()'s, or due by where it stands and the fixed world there (CaptureSettle::isDue).
        bool outdated(const BakeState& st) const;

        /// Judge which layers are owed a bake (BakeState::owed): in play the outdated() ones; behind the loading screen, once the arrays arrive() asked for are made, each not isCurrent().
        void judge(bool covered);

        /// The nearest of the view's first @p n probes that is owed a bake and may begin it; @p n for none.
        size_t firstDue(const GLBakeFrame& frame, size_t n) const;

        /// Of the view's first @p n probes captured under other light, in place and captured CAPTURE_REST ago, the one that has waited longest for how near the eye it is; @p n for none.
        size_t firstStale(const RenderView& view, size_t n) const;

        /// The arrays for @p view's probes: room for a power of two of them at the frame's face size; the smallest for none.
        static GLProbeArray::Shape shapeFor(const RenderView& view);

        /// Ask the arrays for @p shape, dropping every bake when their faces' size changes.
        void request(const GLProbeArray::Shape& shape);

        /// Note what each of the view's first @p n probes would be made from now, and what lights it.
        void seeSources(const GLBakeFrame& frame, size_t n, const CaptureAmbient& ambient);

        /// End the bake under way once its probe lost its layer, a bake it needed was lit by another bake of the volume, or a refresh meets a probe that is owed a bake.
        void endStaleBake(const GLBakeFrame& frame, size_t n);

        /// Record in its layer's state that the bake under way has ended.
        void recordBake();

        /// How many of @p view's probes have their layer (bind()).
        size_t layered(const RenderView& view) const;

    private:
        GLProbeBaker                   m_baker;            ///< Bakes probes, a step a piece.
        GLProbeArray                   m_array;            ///< Shared irradiance + prefilter cube arrays.
        std::vector<BakeState>         m_state;            ///< Per layer: owner, baked, what it was baked from.
        std::vector<uint32_t>          m_nearest;          ///< The view's probes this frame, nearest the eye first by their own size; behind the loading screen those the world came with first.
        std::vector<uint32_t>          m_arrived;          ///< The entity slots of the probes the world had when arrive() asked, sorted.
        std::vector<int>               m_layerOf;          ///< Per view probe this frame: its layer, -1 for none.
        size_t                         m_waiting = 0;      ///< How many of this frame's probes wait for a layer of grown arrays.
        std::vector<uint8_t>           m_seen;             ///< Scratch: per layer, whether its owner is in this frame's view.
        std::vector<uint32_t>          m_active;           ///< Scratch baked-probe indices, cleared each bind().
        Vkm::OpenGL::Block<ProbeBlock> m_block{"probes"};  ///< ProbeBlock: boxes + layers (UBOBindingPoints::PROBES).

        Job        m_job;                             ///< The bake under way, as the probe's state will hold it.
        uint32_t   m_volumeBake  = 0;                 ///< The irradiance volume's bakeId the last update() lit the probes by.
        uint32_t   m_volumeLight = 0;                 ///< The CaptureAmbient::volumeLight of the last update().
        double     m_seconds     = 0.0;               ///< Sums the views' frameSeconds, for BakeState::captured.
        bool       m_toldFull    = false;             ///< Whether the scene's probes past GLProbeArray::MAX_PROBES were logged; until there are none.
        ArrivalDue m_due         = ArrivalDue::None;  ///< What the world that came up behind the loading screen is owed; once Taken, BakeState::owed says which probes.

        const GLIrradianceVolume* m_volume = nullptr;  ///< The volume the last update() was given, which its frame's pieces capture under; null for none.
        const GLIBL&              m_ibl;               ///< The global environment, the captures' backdrop.
};

} // namespace Vkm::Engine
