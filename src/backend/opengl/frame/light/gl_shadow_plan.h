#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/block.h"
#include "vkm_platform/threading/thread_pool.h"

#include "frame/light/gl_shadow_block.h"
#include "frame/light/gl_sun_layer_cache.h"
#include "resource/asset/mesh_asset.h"
#include "storage/light/gl_light_slots.h"
#include "storage/light/gl_shadow_atlas.h"
#include "system/render/render_limits.h"

namespace Vkm::Engine {

class GLAssetMirror;
struct RenderView;
struct RenderObjects;
struct LightData;

/// Which casters a 2D tile draws.
enum class TileCasters : uint8_t {
    Scene,      ///< All of the scene's: a spot's map.
    Movers,     ///< Those that move or sway, under the sun: a cascade's tile.
    Viewmodel,  ///< What casts on a viewmodel, under the sun (RenderObjects::viewmodelCasters).
};

/// A 2D depth render job: rasterize shadow casters into atlas tile `slot`.
struct Shadow2DJob {
    glm::mat4   lightVP      = glm::mat4(1.0f);
    uint32_t    slot         = 0;
    TileCasters casters      = TileCasters::Scene;
    glm::vec2   ditherOrigin = glm::vec2(0.0f);  ///< The tile's lower-left texel in the light's fixed grid, in texels; zero but for a cascade. It holds a cut caster's dither still in the world as the cascade snaps.

    /**
     * @brief Whether the sun casts it.
     *
     * Such a tile is drawn with depth clamped, so a caster nearer the sun than the near plane is flattened onto it.
     */
    bool underSun() const { return casters != TileCasters::Scene; }
};

/// A cube depth render job: six face matrices for the point light at `slot`.
struct ShadowCubeJob {
    glm::mat4 faceVP[6]{};
    glm::vec3 pos   = glm::vec3(0.0f);
    float     range = 0.0f;
    uint32_t  slot  = 0;
};

/// One instanced draw of a shadow batch: casters sharing a mesh, a pose state and, if it cuts their shadow (GLMaterial::cut), a material.
struct ShadowRun {
    uint32_t   first = 0;      ///< Where the run starts in ShadowCasterBatch::order.
    uint32_t   count = 0;      ///< Casters in it.
    bool       posed = false;  ///< Whether the frame posed its casters.
    MeshHandle mesh;
};

/**
 * @brief The casters one shadow job rasterizes, as indices into RenderView::objects, in runs.
 */
struct ShadowCasterBatch {
    std::vector<uint32_t>  order;
    std::vector<ShadowRun> runs;  ///< The groups of `order`: the solid runs first, then the cut runs, those of one material together.

    uint64_t signature = 0;  ///< A hash of the matrix and of each survivor. Zero, drawn in every frame, for a batch with a posed caster or of what is fixed in a sun layer's rectangle.

    glm::mat4 culledFor{0.0f};  ///< The matrix it was culled against.
    uint32_t  culledEdge = 0;   ///< The edge of the tile or face it was culled for, in texels.
    uint64_t  culledAt   = 0;   ///< The plan's count of changes when it was culled.

    std::vector<uint32_t> fixedSurvivors;         ///< The fixed casters among the survivors, in order; kept while the matrix, the edge and RenderObjects::fixedSerial hold.
    uint64_t              fixedPlaces       = 0;  ///< A hash of where those stand, which the signature takes whole.
    uint64_t              culledFixedSerial = 0;  ///< RenderObjects::fixedSerial they were culled at.
};

/**
 * @brief Builds the frame's shadow plan, culls its casters on the thread pool, and owns the ShadowBlock UBO.
 */
class GLShadowPlan {
    public:
        GLShadowPlan();
        ~GLShadowPlan();

        GLShadowPlan(const GLShadowPlan& other) = delete;
        GLShadowPlan& operator=(const GLShadowPlan& other) = delete;

        GLShadowPlan(GLShadowPlan && other) = delete;
        GLShadowPlan& operator=(GLShadowPlan && other) = delete;

    public:
        /**
         * @brief Plan the frame's shadows: assign atlas slots, fit the matrices, record the jobs.
         *
         * Call before GLLights::update and uploadAndBind, and only for a frame whose shadow pass runs.
         *
         * @param view      Its lights, its camera, and its objects, which the cull reads until finishCull().
         * @param mirror    Already synced, and unchanged until finishCull().
         * @param tileRes   The largest tile's edge as the atlas built it (GLShadowAtlas::tileResolution), not as asked.
         * @param sunShines Whether any of the sunlight comes through the clouds. Without it the sun's layers alone are kept, so that they are there as the sky opens.
         */
        void build(const RenderView& view, const GLAssetMirror& mirror, uint32_t tileRes, bool sunShines);

        /// Cull every tile and draw every sun layer again in the next plan: for a new world or program.
        void invalidate();

        /**
         * @brief Per 2D slot, the edge of its tile in texels, as build() sized it.
         *
         * @return Valid until the next build().
         */
        const std::vector<uint32_t>& tileSizes() const { return m_tileSizes; }

        /**
         * @brief Point each 2D slot's GPU entry at its tile, once the atlas has laid them out.
         *
         * @param atlas The atlas, laid out from tileSizes().
         */
        void placeTiles(const GLShadowAtlas& atlas);

        /// Upload the ShadowBlock UBO and bind it to its binding point.
        void uploadAndBind();

        /**
         * @brief Join the caster cull that build forked.
         *
         * Call before reading a batch, and before the frame ends either way.
         */
        void finishCull();

        /**
         * @brief The light the cascades were fitted for this frame, the first directional caster by entity slot unless the budget refused it; -1 for none.
         *
         * @return An index into `RenderView::SceneLists::lights`; valid until the next build().
         */
        int sunLight() const { return m_sunLight; }

        /**
         * @brief The packed shadow slot of each light this frame, -1 for none.
         *
         * A light past the span's end has none.
         *
         * @return A view of the slots, in light order; valid until the next build().
         */
        LightSlots lightSlots() const { return {m_lightSlot, m_lightCount}; }

        /**
         * @brief The 2D depth jobs (directional cascades, spots and the viewmodel's) for this frame.
         *
         * @return The jobs, in atlas-slot order; valid until the next build().
         */
        const std::vector<Shadow2DJob>& jobs2D() const { return m_jobs2D; }

        /**
         * @brief The cube depth jobs (point lights) for this frame.
         *
         * @return The jobs, in cube-slot order; valid until the next build().
         */
        const std::vector<ShadowCubeJob>& jobsCube() const { return m_jobsCube; }

        /**
         * @brief The rectangles of the sun's layers to draw again this frame.
         *
         * @return The jobs; valid until the next build().
         */
        const std::vector<SunLayerJob>& layerJobs() const { return m_sunLayers.jobs(); }

        /// Whether OPEN_SKY_LAYER shows this frame's world.
        bool seesOpenSky() const { return m_data.openSky != 0; }

        /// Have OPEN_SKY_LAYER drawn again, as another plan has drawn into it.
        void forgetOpenSky() { m_sunLayers.forgetOpenSky(); }

        /**
         * @brief Casters surviving the cull for layer job @p jobIndex.
         *
         * @param jobIndex Index into layerJobs().
         * @return The batch.
         */
        const ShadowCasterBatch& layerBatch(size_t jobIndex) const { return m_layerBatches[jobIndex]; }

        /**
         * @brief Casters surviving the cull for 2D job @p jobIndex.
         *
         * @param jobIndex Index into jobs2D().
         * @return The batch.
         */
        const ShadowCasterBatch& batch2D(size_t jobIndex) const { return m_batches2D[jobIndex]; }

        /**
         * @brief Casters surviving the cull for one face of a cube job.
         *
         * @param jobIndex Index into jobsCube().
         * @param face     Cube face, 0-5.
         * @return The batch.
         */
        const ShadowCasterBatch& batchCube(size_t jobIndex, uint32_t face) const {
            return m_batchesCube[jobIndex * 6 + face];
        }

    private:
        /**
         * @brief The cull's task body, lent to the thread pool's batch.
         */
        struct CullTaskBody {
            GLShadowPlan* self;

            void operator()(size_t task) const { self->cullTask(task); }
        };

        /// A spot's tile edge, by the spot's entity slot.
        struct SpotTile {
            uint32_t entitySlot = 0;
            uint32_t size       = 0;
        };

        /// How a caster's vertices are drawn, in the order a tile draws them.
        enum class Kind : uint8_t {
            Static,
            Skinned,  ///< Of the skinned layout, drawn as stored.
            Posed,
            Count,
        };

        /**
         * @brief A survivor and the group it is drawn in.
         *
         * Those of one group make a run.
         */
        struct Grouped {
            uint64_t group  = 0;  ///< See groupOf().
            uint32_t object = 0;
        };

        /**
         * @brief One cull task's workspace, kept between frames.
         */
        struct CullScratch {
            std::vector<uint32_t> survivors;  ///< Frustum survivors, before they are grouped.
            std::vector<Grouped>  grouped;    ///< The same, each with its group.
            std::vector<Grouped>  sorted;     ///< Where a step of their sort puts them.
        };

        /// What one cull task tests its casters against.
        struct CullJob {
            const uint32_t* first          = nullptr;          ///< The casters to test, a range of a list.
            const uint32_t* end            = nullptr;
            bool            movingOnly     = false;            ///< Only the moving casters; the fixed survivors are the last cull's.
            bool            swaying        = false;            ///< RenderObjects::swaying too, which no list of movers holds.
            glm::mat4       viewProjection = glm::mat4(1.0f);  ///< The tile's or face's matrix.
            uint32_t        edge           = 0;                ///< The tile's or face's edge, in texels: a caster spanning fewer than MIN_CASTER_TEXELS of them is culled.
            bool            everySize      = false;            ///< Culls no caster for its size: the viewmodel's tile, which is seen from close by.
            bool            underSun       = false;            ///< Culled with no near plane (Shadow2DJob::underSun).

            const SunLayerJob* layer = nullptr;  ///< What of a sun layer it draws; null for a tile or face. Signed for its movers alone.
        };

    private:
        /**
         * @brief Start a plan: no job, slot or tile yet; the camera and the tile size as @p view and @p tileRes have them.
         *
         * @param view    Its lights, its camera and its settings.
         * @param tileRes The largest tile's edge as the atlas built it; a new one empties the sun layers.
         */
        void reset(const RenderView& view, uint32_t tileRes);

        /**
         * @brief List the lights that cast this frame into m_shadowOrder, in the order they take tiles: the sun, the spots, then what casts through a cube.
         *
         * Of more spots or lamps than fit, those that get a tile come first: Light::shadowPriority picks them, then nearness.
         *
         * @param view Its lights and its camera.
         */
        void orderLights(const RenderView& view);

        /**
         * @brief Fit each light of m_shadowOrder into its tiles or cube, and say once when the budget refuses some.
         *
         * @param view   Its lights and its objects.
         * @param mirror The fixed casters' copies, which a sun layer shows.
         */
        void fitLights(const RenderView& view, const GLAssetMirror& mirror);

        /**
         * @brief Fork the cull of the caster list against every job recorded this frame.
         *
         * @param view   Supplies the objects and the casters among them.
         * @param mirror The casters' meshes and materials.
         */
        void cullCasters(const RenderView& view, const GLAssetMirror& mirror);

        /// Count the frame in m_changes if an object of it, or something a caster draws, differs from the last plan's.
        void noteChanges(const RenderObjects& objects, const GLAssetMirror& mirror);

        /// Say which tasks cull again (m_recull), and which of those test only what moves (m_movingOnly).
        void markRecull(const RenderObjects& objects);

        /**
         * @brief The group of a caster of kind @p kind, mesh @p mesh and cutting material @p cutBy, 0 for a solid one.
         *
         * Groups sort in the order a tile draws them.
         */
        static uint64_t groupOf(Kind kind, uint32_t cutBy, uint32_t mesh) {
            const uint32_t stretch = cutBy * static_cast<uint32_t>(Kind::Count) + static_cast<uint32_t>(kind);
            return static_cast<uint64_t>(stretch) << 32 | mesh;
        }

        /// The kind groupOf() made @p group from.
        static Kind kindOf(uint64_t group) {
            return static_cast<Kind>((group >> 32) % static_cast<uint32_t>(Kind::Count));
        }

        /// For each cube that culls again, list the casters its light's sphere reaches: what its six faces test.
        void listCubeCandidates(const RenderObjects& objects);

        /// Queue the cull's tasks on the pool, as one batch finishCull waits for.
        void runCull();

        /**
         * @brief Cull @p job's casters into @p batch, grouped into runs and signed as ShadowCasterBatch says.
         *
         * @param batch   Output; its order (object indices) and runs are rebuilt.
         * @param scratch The task's workspace.
         * @param job     The casters it tests, and the matrix and edge it tests them against.
         */
        void cullInto(ShadowCasterBatch& batch, CullScratch& scratch, const CullJob& job) const;

        /**
         * @brief Gather into @p scratch the casters @p job tests that its frustum holds and that are not too small for its tile, the reused fixed ones first.
         *
         * @param batch   Its fixed survivors are reused, or listed again.
         * @param scratch Takes the survivors.
         * @param job     The casters and the matrix and edge they are tested against.
         */
        void collectSurvivors(ShadowCasterBatch& batch, CullScratch& scratch, const CullJob& job) const;

        /**
         * @brief Look up what each survivor draws, for both its signature and its run.
         *
         * @param batch   Takes the signature; its fixed survivors are collected.
         * @param scratch The survivors; takes the group of each.
         * @param job     The matrix it was culled for, and whether it is signed.
         */
        void signSurvivors(ShadowCasterBatch& batch, CullScratch& scratch, const CullJob& job) const;

        /**
         * @brief Group the survivors into @p batch's order and runs, a run's survivors in the order they came.
         *
         * @param batch   Takes the order and the runs.
         * @param scratch The survivors with their groups, and the room the sort takes.
         * @param job     What they were culled for, which picks the mesh of each run.
         */
        void groupSurvivors(ShadowCasterBatch& batch, CullScratch& scratch, const CullJob& job) const;

        /// The mesh @p job draws @p object with: in a sun layer the level its texel picks (SunLayerJob::levelsAt), else the eye's.
        const MeshHandle& meshFor(const CullJob& job, uint32_t object) const;

        /**
         * @brief Cull one job's casters into its batch: a 2D tile, a cube face or a sun layer's rectangle.
         *
         * @param task The 2D jobs first, then six faces per cube job, then the layer jobs.
         */
        void cullTask(size_t task);

        /**
         * @brief The edge, in texels, of what cull task @p task draws into.
         *
         * @param task As cullTask's.
         * @return A 2D job's tile as build() sized it, or a cube's face.
         */
        uint32_t edgeOf(size_t task) const;

        /**
         * @brief Fit the sun's cascades, a sun layer and a movers' tile each, and write their GPU entries and jobs.
         *
         * @param view       Supplies the camera, and the fixed casters' reach along the sun.
         * @param mirror     The fixed casters' copies, which a sun layer shows.
         * @param light      The directional light.
         * @param lightIndex Its index in the frame's light list.
         * @param next2D     The next free 2D slot, advanced past the movers' tiles.
         */
        void fitSun(
            const RenderView& view,
            const GLAssetMirror& mirror,
            const LightData& light,
            uint32_t lightIndex,
            uint32_t& next2D
        );

        /**
         * @brief Fit what moves under the sun in a cascade into the next free 2D slot.
         *
         * @param light     The sun.
         * @param halfWidth Half the width it covers, in meters.
         * @param next2D    The next free 2D slot, advanced past the one taken. Its tile is drawn while the sun shines.
         */
        void fitMovers(const LightData& light, float halfWidth, uint32_t& next2D);

        /**
         * @brief Fit a spot light into the next free 2D atlas slot.
         *
         * @param light      The spot light.
         * @param lightIndex Its index in the frame's light list.
         * @param next2D     The next free 2D slot, advanced past the one taken.
         */
        void fitSpot(const LightData& light, uint32_t lightIndex, uint32_t& next2D);

        /**
         * @brief A spot's tile edge: SPOT_TEXELS_PER_PIXEL texels per pixel its cone covers, as a power of two.
         *
         * @param light   The spot light.
         * @param range   Its range, as the fit clamped it.
         * @param largest The largest edge it may have.
         * @return The edge in texels, from SHADOW_ATLAS_MIN_TILE_RES to @p largest.
         */
        uint32_t spotTileSize(const LightData& light, float range, uint32_t largest) const;

        /**
         * @brief Fit what casts on the viewmodels in view under the sun into 2D slot @p slot, round those viewmodels.
         *
         * @param light   The sun.
         * @param objects The frame's objects, a viewmodel in view among them.
         * @param slot    The free 2D slot.
         */
        void fitViewmodel(const LightData& light, const RenderObjects& objects, uint32_t slot);

        /// The edge of the viewmodel's tile, in texels: half the largest, as it shares a block of the atlas with the last spot's.
        uint32_t viewmodelTileSize() const { return m_tileRes / 2; }

        /**
         * @brief Fit a point light into the next free shadow cube.
         *
         * @param light      The point light.
         * @param lightIndex Its index in the frame's light list.
         * @param nextCube   The next free cube, advanced past the one taken.
         */
        void fitPoint(const LightData& light, uint32_t lightIndex, uint32_t& nextCube);

    private:
        Vkm::OpenGL::Block<ShadowUBOData> m_block{"shadow_plan"};
        ShadowUBOData                     m_data{};

        int      m_lightSlot[Config::MAX_LIGHTS]{};  ///< Per light that made the GPU list, its slot.
        uint32_t m_lightCount = 0;
        int      m_sunLight   = -1;

        uint32_t m_refused      = 0;      ///< Shadow casters this frame that found no free atlas tile.
        bool     m_budgetLogged = false;  ///< Whether a refusal has been reported, once a run.

        uint32_t m_tileRes = 0;  ///< The atlas's largest tile this frame.

        bool m_viewmodelShaded = false;  ///< Whether something casts on a viewmodel in view under the sun, which takes a tile.

        std::vector<uint32_t> m_tileSizes;  ///< Per 2D slot, its tile's edge in texels.

        std::vector<SpotTile> m_spotTiles;      ///< Per spot, its tile's edge last frame: what a spot shrinks from.
        std::vector<SpotTile> m_spotTilesNext;  ///< This frame's, swapped in.

        // The camera, for how much of the screen a spot covers.
        glm::vec3 m_eye          = glm::vec3(0.0f);
        float     m_focalPixels  = 1.0f;  ///< projection[1][1] times half the scene's height.
        bool      m_orthographic = false;

        bool m_soft      = true;  ///< RenderSettings::softShadows: a sun with a size filters its movers' tile and the viewmodel's.
        bool m_sunShines = true;  ///< As build() was told.

        GLSunLayerCache m_sunLayers;

        std::vector<uint32_t> m_shadowOrder;  ///< This frame's shadow-casting lights, in the order they take tiles.

        std::vector<Shadow2DJob>   m_jobs2D;
        std::vector<ShadowCubeJob> m_jobsCube;

        // Cull results, by job, six for each cube job.
        std::vector<ShadowCasterBatch> m_batches2D;
        std::vector<ShadowCasterBatch> m_batchesCube;
        std::vector<ShadowCasterBatch> m_layerBatches;

        // The cull's scratch, kept between frames.
        std::vector<std::vector<uint32_t>> m_cubeCandidates;  ///< Per point light, the casters its sphere reaches.
        std::vector<CullScratch>           m_scratch;         ///< One workspace per cull task.
        std::vector<uint8_t>               m_recull;          ///< Per cull task: whether its batch is culled again this frame, or reused from the last.
        std::vector<uint8_t>               m_movingOnly;      ///< Per 2D job culled again: whether only its moving casters are (fixedSurvivors stand).

        uint64_t m_changes         = 1;      ///< The plans that found an object or a caster's copy changed (noteChanges()). A batch culled since the last of them stands.
        uint64_t m_serial          = 0;      ///< RenderObjects::serial of the last plan.
        size_t   m_casterCount     = 0;      ///< The last plan's casters, the viewmodel's among them.
        bool     m_windy           = false;  ///< Whether a wind blew (RenderObjects::windy).
        uint64_t m_castersRevision = 0;      ///< GLAssetMirror::castersRevision() of the last plan.

        // The forked cull: what it reads, its task body, and the batch finishCull() waits for.
        const RenderView*    m_cullView   = nullptr;
        const GLAssetMirror* m_cullMirror = nullptr;
        CullTaskBody         m_cullTaskBody{this};
        Platform::Batch      m_cullBatch{m_cullTaskBody};  ///< Last, so that its work ends before what it writes goes.
};

} // namespace Vkm::Engine
