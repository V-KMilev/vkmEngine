#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/fence.h"
#include "vkm_opengl/buffer/in_use_ring.h"
#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/shader/shader_builds.h"
#include "vkm_opengl/target/frame_buffer.h"

#include "system/render/render_backend.h"
#include "system/render/render_view.h"
#include "core/frame/arrival/arrival_stages.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame_work.h"
#include "core/frame_job.h"

#include "gl_forward_programs.h"
#include "pass/gl_frame_context.h"
#include "storage/gl_target.h"
#include "asset/gl_asset_mirror.h"
#include "asset/gl_asset_programs.h"
#include "asset/gl_spent_textures.h"
#include "storage/light/gl_atmosphere.h"
#include "frame/gl_camera.h"
#include "frame/gl_weather.h"
#include "frame/snow/gl_snow.h"
#include "frame/gl_gpu_timer.h"
#include "frame/gl_frame_times.h"
#include "frame/gl_frame_reader.h"
#include "frame/water/gl_water.h"
#include "storage/light/gl_lightmaps.h"
#include "storage/light/gl_cluster_grid.h"
#include "offline/capture/gl_cube_convolver.h"
#include "storage/light/gl_ibl.h"
#include "offline/gl_sky.h"
#include "frame/draw/gl_instance_batcher.h"
#include "offline/gl_irradiance_baker.h"
#include "offline/gl_lightmap_baker.h"
#include "storage/light/gl_irradiance_volume.h"
#include "frame/light/gl_lights.h"
#include "frame/gl_object_buffer.h"
#include "frame/draw/gl_occlusion_cull.h"
#include "offline/gl_probe_manager.h"
#include "offline/gl_capture_lighting.h"
#include "offline/gl_fixed_world.h"
#include "offline/capture/gl_caster_depth.h"
#include "offline/capture/gl_capture_shadow.h"
#include "offline/capture/gl_scene_capture.h"
#include "gl_screen_triangle.h"
#include "storage/light/gl_shadow_atlas.h"
#include "frame/light/gl_shadow_plan.h"
#include "frame/light/gl_shadow_programs.h"
#include "frame/gl_skin_palette.h"
#include "frame/gl_stand_ins.h"
#include "frame/gl_warming.h"
#include "pass/light/gl_atmosphere_pass.h"
#include "pass/light/gl_cluster_pass.h"
#include "pass/light/gl_fog_pass.h"
#include "pass/light/gl_gtao_pass.h"
#include "pass/light/gl_reflection_pass.h"
#include "pass/overlay/gl_debug_draw_pass.h"
#include "pass/overlay/gl_grid_pass.h"
#include "pass/overlay/gl_loading_pass.h"
#include "pass/overlay/gl_splash_pass.h"
#include "pass/overlay/gl_ui_pass.h"
#include "pass/post/gl_bloom_pass.h"
#include "pass/post/gl_composite_pass.h"
#include "pass/post/gl_exposure_pass.h"
#include "pass/post/gl_upscale_pass.h"
#include "pass/scene/gl_decal_pass.h"
#include "pass/scene/gl_depth_prepass.h"
#include "pass/scene/gl_forward_pass.h"
#include "pass/scene/gl_outline_pass.h"
#include "pass/scene/gl_particle_pass.h"
#include "pass/scene/gl_resolve_pass.h"
#include "pass/scene/gl_shadow_pass.h"
#include "pass/scene/gl_skybox_pass.h"
#include "pass/scene/gl_under_glass_pass.h"
#include "pass/scene/gl_water_pass.h"
#include "pass/scene/gl_weather_pass.h"

namespace Vkm::Platform {
    class WindowSurface;
}

namespace Vkm::Engine {

struct GLFrameContext;

/**
 * @brief The OpenGL RenderBackend: owns the GL state, the GPU copies of the assets and the passes in their order.
 *
 * It draws but does not present: the engine loop swaps after the editor UI.
 */
class GLBackend : public RenderBackend {
    public:
        /// What an editor's preview draws with, lent between frames (previewParts()).
        struct PreviewParts {
            Vkm::OpenGL::FrameBuffer& window;     ///< Bound again once a preview is drawn.
            GLAssetMirror&            mirror;
            Vkm::OpenGL::StreamRing&  stream;     ///< Its writes end with the frame's.
            const GLIBL&              ibl;
            const GLShadowAtlas&      shadows;    ///< Bound for the shader; a preview casts no shadow.
            GLForwardPrograms&        programs;
            GLSceneCapture&           capture;    ///< Draws the sky behind a preview.
            GLCubeConvolver&          convolver;  ///< Convolves the previews' studio.
            FrameWork&                work;       ///< The last frame's; making the studio takes from it.
        };

        /**
         * @brief The most storage blocks one stage of the renderer's programs declares, and one program in all its stages.
         *
         * A driver also counts the blocks that a stage never reads. The engine does not start on a GPU that allows fewer (init()), and a GPU test holds both numbers to the programs.
         */
        static constexpr uint32_t MOST_STAGE_STORAGE_BLOCKS   = 8;
        static constexpr uint32_t MOST_PROGRAM_STORAGE_BLOCKS = 13;

    public:
        GLBackend();
        ~GLBackend() override;

        GLBackend(const GLBackend& other) = delete;
        GLBackend& operator=(const GLBackend& other) = delete;

        GLBackend(GLBackend && other) = delete;
        GLBackend& operator=(GLBackend && other) = delete;

    public:
        /**
         * @brief The surface openWindow draws this backend's window through.
         *
         * @return A GL window surface: context hints, loader and swap.
         */
        static std::unique_ptr<Platform::WindowSurface> windowSurface();

        /// None: GLEditorBackend adds the editor's hooks.
        EditorRenderHooks* editorHooks() override { return nullptr; }

    public:
        bool init(Platform::Window* window) override;
        void render(const RenderView& view, const ResourceManager& resources) override;

        uint32_t maxAnisotropy() const override;
        bool isUploaded(const TextureHandle& texture, uint64_t version) const override;
        bool isUploaded(const MeshHandle& mesh, uint64_t version) const override;
        RenderReadiness readiness() const override;
        std::optional<double> gpuSeconds() const override { return m_times.gpuSeconds(); }
        std::optional<double> latency() const override { return m_times.latency(); }
        void drawn() override { m_times.drawn(); }
        void presented(std::chrono::steady_clock::time_point began, bool vsync, double refresh) override { m_times.presented(began, vsync, refresh); }
        bool readFrame(const RenderView& view) override;
        bool collectFrame(FramePixels& frame, bool wait) override;

        /**
         * @brief The warming of the world drawn last.
         *
         * For tests.
         *
         * @return The backend's.
         */
        const GLWarming& warming() const { return m_warming; }

        /**
         * @brief The backend's own world, through which every program draws first.
         *
         * For tests.
         *
         * @return The backend's.
         */
        const GLStandIns& standIns() const { return m_standIns; }
        GLStandIns&       standIns()       { return m_standIns; }

        /**
         * @brief Every object's transform, as the last frame that read the world sent it.
         *
         * For tests.
         *
         * @return The backend's.
         */
        const GLObjectBuffer& objects() const { return m_objects; }

        /**
         * @brief The world's lightmaps, as the last frame that read the world left them.
         *
         * @return The backend's.
         */
        const GLLightmaps& lightmaps() const { return m_lightmaps; }

        /// Lightmap texels per meter (GLLightmapBaker::detail()).
        float bakedDetail() const { return m_lightmapBaker.detail(); }

        /**
         * @brief The sky and the bake of its light, as the last frame left them.
         *
         * For tests.
         *
         * @return The backend's.
         */
        const GLSky& sky() const { return m_sky; }

        /**
         * @brief The GPU copies of the assets.
         *
         * For tests.
         */
        const GLAssetMirror& mirror() const { return m_mirror; }

        /**
         * @brief The textures let go of and still to be freed.
         *
         * For tests.
         */
        const GLSpentTextures& spent() const { return m_spent; }

        /// Whether no bake is under way or owed.
        bool bakesRest() const {
            return !m_sky.baking() && m_irradianceBaker.resting() && m_lightmapBaker.resting()
                && m_probes.resting(m_irradiance.isReady() ? m_irradiance.lightId() : 0u);
        }

    protected:
        /**
         * @brief The parts a preview draws with, once its programs are ready.
         *
         * @return None until then.
         */
        std::optional<PreviewParts> previewParts();

        /// The GPU copies of the assets.
        GLAssetMirror& mirror() { return m_mirror; }

        /// The light baked from the scene's sky.
        const GLIBL& ibl() const { return m_ibl; }

        /**
         * @brief Builds again each program whose source changed on disk.
         *
         * One that fails to compile keeps its last build.
         *
         * @param files The latest look at the sources.
         * @return How many were built again. Any rebuild redraws the kept shadow tiles and sun layers, as an include can reach several programs.
         */
        uint32_t rebuildChangedPrograms(Vkm::OpenGL::ShaderFiles files);

    private:
        /**
         * @brief Sets shaderSources(): where the programs are read from, and the constants put before every stage.
         *
         * Declared first: members below compile programs in their constructors, and the library refuses sources set once a program is made.
         */
        struct ConstantsInstalled {
            ConstantsInstalled();
        };

        /**
         * @brief Builds the programs made so far, as one used while the driver compiles others waits for them all.
         *
         * Declared after what draws while the rest compile.
         */
        struct ChromeBuilt {
            ChromeBuilt();
        };

        /// A pass and the name of its profiler zones.
        struct PassEntry {
            const char* name;
            GLPass&     pass;
        };

        static constexpr size_t PASS_COUNT    = 27;
        static constexpr size_t CHROME_PASSES = 3;  ///< The last passes: the UI, the splash and the loading screen.

        /// What a frame draws, decided before it draws (kindOf()).
        enum class FrameKind : uint8_t {
            Empty,      ///< Nothing: no pixels, or a replaced world with no frame yet.
            Compiling,  ///< The chrome alone, until the world's programs are ready (programsReady()).
            Hidden,     ///< The chrome over black: the loading screen or the splash covers the world, or the stand-ins are owed.
            Blank,      ///< The game's UI and the chrome over black: with no active camera there is no world to draw.
            World,      ///< The world, as the eye sees it.
        };

        /// What a frame draws the world from: the frame's own copies or the stand-ins' (GLStandIns).
        struct WorldSource {
            const RenderView& view;
            GLAssetMirror&    mirror;
            GLObjectBuffer&   objects;
            GLShadowPlan&     plan;
            GLLightmaps&      lightmaps;
            ShownClouds       clouds;  ///< None over the stand-ins.
        };

    private:
        /**
         * @brief Readies the caches a frame of @p view reads: what a replaced world drops, the assets' GPU copies.
         *
         * @param view      The frame's view.
         * @param resources What its handles resolve to.
         */
        void beginFrame(const RenderView& view, const ResourceManager& resources);

        /// Ends a drawn frame: binds the window, keeps memory in use, fences the stream, ends the mirror's jobs and collects the GPU zones.
        void endFrame(const RenderView& view);

        /// Follows the sky the view's environment asks for, beginning a bake where one is owed.
        void followSky(const RenderView& view);

        /// Sizes the shadow atlas to the view's settings and binds it.
        void bindShadowAtlas(const RenderView& view);

        /**
         * @brief Drops every GPU cache the world it was built from has outlived.
         *
         * The one place that does.
         *
         * @param view Carries the world epoch and the new world's objects.
         */
        void onWorldReplaced(const RenderView& view);

        /**
         * @brief Moves a world that comes up behind the loading screen through the stages Uploads to Captures.
         *
         * As the last of them closes, it says in the log whether the graphics card ran out of memory. Nothing when no world comes up.
         *
         * @param view The frame's view, its assets synced and its sky followed. It lends the stages (RenderView::arrival).
         */
        void advance(const RenderView& view);

        /// What is left of Stage::Objects: the draws up to @p mark that the copies of @p objects do not hold yet, and the room that the stream still takes.
        uint32_t objectsLeft(const RenderObjects& objects, uint64_t mark) const;

        /// Whether the frame of @p view sends up the covered world (raiseWorld()): its stages have reached its objects and a camera gathered them.
        static bool raises(const RenderView& view);

        /**
         * @brief Whether nothing of the world shows in the frame of @p view, so the stand-ins may draw in its place: the loading screen covers it, the splash shows while program checks are quick, or no frame has shown the world yet.
         *
         * @param view The frame's view.
         */
        bool hidden(const RenderView& view) const;

        /// Whether the stand-ins are owed in the frame of @p view: hidden() and a slice is due.
        bool standInsDue(const RenderView& view) const;

        /**
         * @brief What the frame of @p view draws once the programs are ready.
         *
         * @param view The frame's view, its assets synced and its sky followed.
         * @return Hidden behind the loading screen, under the splash until its last fade (SplashFrame::ending), or while the stand-ins are owed (standInsDue()); else World through a camera, and Blank without one.
         */
        FrameKind kindOf(const RenderView& view) const;

        /**
         * @brief Sends up a world the loading screen covers, without drawing it: its objects and their lightmap places.
         *
         * @param view The frame's view, with a camera and a world that comes up.
         */
        void raiseWorld(const RenderView& view);

        /**
         * @brief Gives the frame's stream room for all objects and bones of @p view (GLObjectBuffer::mostBytes()) to fill to FILL_MARK.
         *
         * Its regions take it a frame each (StreamRing::reserve()), up to MOST_REGION_BYTES, and the Objects stage waits for the last.
         */
        void makeStreamRoom(const RenderView& view);

        /**
         * @brief Whether every program built so far has compiled and been checked; latched once true.
         *
         * Until then a frame draws the chrome alone.
         *
         * @param view The frame's view.
         * @return True once all were ready.
         */
        bool programsReady(const RenderView& view);

        /**
         * @brief Draws the chrome alone over black: the splash, or the loading screen's backdrop with its steps and words.
         *
         * In a Blank frame the game's UI is under them.
         *
         * @param view The frame's view.
         */
        void drawChrome(const RenderView& view);

        /**
         * @brief Draws a world through the passes: uploads what its copies lack, binds them, sets up the frame's targets, shadows, buckets and blocks, then runs the passes.
         *
         * It relies on nothing another world's draw left, so a frame may draw several in any order.
         *
         * @param source    What it draws, and the copies it draws through.
         * @param listed    Which of its objects: the camera's, or a slice.
         * @param draw      What it draws: the eye's frame, the warming's slice or the stand-ins' (GLFrameContext::draw).
         * @param continues Whether the frame before drew this world as the eye sees it (GLFrameContext::continues).
         */
        void drawWorld(
            const WorldSource& source,
            const std::vector<uint32_t>& listed,
            GLFrameContext::Draw draw,
            bool continues
        );

        /// The frame's own world source for @p view.
        WorldSource worldOf(const RenderView& view);

        /**
         * @brief Sizes the scene's targets to the view: the resolved one, and its multisampled twin while MSAA is on.
         *
         * @param view The frame's view.
         * @return Where the scene draws: the twin while there is one, else the resolved target.
         */
        GLTarget& sizeTargets(const RenderView& view);

        /// Plan the frame's shadows and lay their tiles out in the atlas.
        void planShadows(const WorldSource& source);

        /// Uploads and binds the frame's camera, lights and shadow blocks.
        void uploadFrameBlocks(const WorldSource& source);

        /// Runs the first @p count passes in order, each from the state passState() sets.
        void runPasses(GLFrameContext& ctx, size_t count);

        /// Plot the frame's counts for the profiler.
        void plotFrame(const RenderView& view, const GLFrameContext& ctx) const;

        /**
         * @brief Sends up the transform, flags, first bone and box of every object the source's copies lack.
         *
         * @param source What the frame draws, or raises under the loading screen.
         * @param paced  Whether the Objects job sends the missing objects; false sends all of them now.
         */
        void uploadObjects(const WorldSource& source, bool paced);

        /**
         * @brief The context the passes of a frame of @p source read.
         *
         * @param source      What the frame draws.
         * @param sceneRender Where the scene draws: the multisampled target or the resolved one.
         * @return The context, its frame-varying parts left at their defaults.
         */
        GLFrameContext frameContext(const WorldSource& source, GLTarget& sceneRender);

        /// Put the state every pass starts from: the default, with this frame's depth convention.
        void passState();

        /**
         * @brief Splits the objects into the opaque, alpha-mask and transparent buckets, with one material resolve each.
         *
         * An object whose material has no GPU copy counts as opaque. Water with waves is in none: it draws on its grid (GLWater).
         *
         * @param source Whose objects are split.
         * @param listed Which of them: the camera's, or a slice.
         */
        void partitionDrawables(const WorldSource& source, const std::vector<uint32_t>& listed);

        /// Records, after a frame of @p view, what the stand-ins owe and whether the next frame reads the world (RenderReadiness::readsWorld).
        void settle(const RenderView& view);

        /**
         * @brief Begins the bakes' work (beginBakes()) and runs their jobs in their own lane.
         *
         * The one place that does.
         *
         * @param view The frame's view.
         */
        void runBakes(const RenderView& view);

        /// What is left of the bakes that the world coming up is owed.
        uint32_t capturesLeft() const;

        /**
         * @brief Begins each bake's work: the irradiance volume, the lightmaps and the probes (beginProbes()).
         *
         * Their update()s say when.
         *
         * Only from a view with a camera: a frame without one lists nothing, which is not an empty scene.
         *
         * @param frame The frame the bakes take their pieces in.
         */
        void beginBakes(const GLBakeFrame& frame);

        /**
         * @brief Begins the probes' work once the volume, which lights their captures, is done (volumeDue()).
         *
         * @param frame The frame the probes take their pieces in.
         */
        void beginProbes(const GLBakeFrame& frame);

        /**
         * @brief The ambient light a capture begun now takes.
         *
         * @param view   Supplies the sky's strength.
         * @param volume What lights the captured surfaces; null for the sky alone.
         */
        CaptureAmbient captureAmbient(const RenderView& view, const GLIrradianceVolume* volume) const;

        /**
         * @brief Whether the irradiance volume has a bake under way or to begin.
         *
         * With @p covered, only what the world coming up is owed.
         */
        bool volumeDue(bool covered) const;

        /// Whether the frame raises a world at @p stage.
        bool isAt(ArrivalStages::Stage stage) const;

        /**
         * @brief A program to start or to check.
         *
         * None under the splash once a check was slow.
         */
        std::optional<FrameJob::Piece> programsNext();

        /**
         * @brief Gives the driver one program to compile, or checks one once it is done with them all.
         *
         * One that failed throws here, at startup, not at its first use.
         */
        uint64_t programsRun(uint64_t most);

        /// The next piece of an image the splash or the loading screen draws (GLNamedImage::next()).
        std::optional<FrameJob::Piece> imagesNext();

        /// Does that piece.
        uint64_t imagesRun(uint64_t most);

        /// The stand-ins' next slice while they are owed (GLStandIns::slice()).
        std::optional<FrameJob::Piece> standInsNext();

        /**
         * @brief Draws the stand-ins' next slice of at most @p most items (drawStandIns()).
         *
         * @return The items laid.
         */
        uint64_t standInsRun(uint64_t most);

        /// Draws the slice the stand-ins laid, then warms its bakes (GLStandIns::Bakes).
        void drawStandIns();

        /// The warming's next slice (GLWarming::slice()), in its stage.
        std::optional<FrameJob::Piece> warmingNext();

        /**
         * @brief Draws the warming's next slice of at most @p most objects.
         *
         * @return The objects drawn.
         */
        uint64_t warmingRun(uint64_t most);

        /// The next piece, in tiles, of the ground under the snow (GLSnow::next()).
        std::optional<FrameJob::Piece> snowNext();

        /**
         * @brief Works out that piece of at most @p most tiles.
         *
         * @return The tiles done.
         */
        uint64_t snowRun(uint64_t most);

        /// The irradiance volume's next piece (GLIrradianceBaker::next()).
        std::optional<FrameJob::Piece> volumeNext();

        /**
         * @brief Takes the volume's piece of at most @p most units, and begins the probes once the volume is done.
         *
         * @return The units done.
         */
        uint64_t volumeRun(uint64_t most);

        /// The lightmaps' next piece (GLLightmapBaker::next()).
        std::optional<FrameJob::Piece> lightmapsNext();

        /**
         * @brief Takes the lightmaps' piece of at most @p most units.
         *
         * @return The units done.
         */
        uint64_t lightmapsRun(uint64_t most);

        /// The probes' next piece (GLProbeManager::next()), once the volume is done (volumeDue()).
        std::optional<FrameJob::Piece> probesNext();

        /**
         * @brief Takes the probes' piece of at most @p most units.
         *
         * @return The units done.
         */
        uint64_t probesRun(uint64_t most);

        /// The next piece, in objects, of what the world's copies lack (GLObjectBuffer::written()).
        std::optional<FrameJob::Piece> objectsNext();

        /**
         * @brief Writes that piece (GLObjectBuffer::fill()).
         *
         * @return Its objects.
         */
        uint64_t objectsRun(uint64_t most);

        /// One column of object copies past FILL_MARK to make room for ahead (GLObjectBuffer::grow()).
        std::optional<FrameJob::Piece> columnsNext();

        /**
         * @brief Makes room for one column.
         *
         * @return One.
         */
        uint64_t columnsRun(uint64_t most);

        /// The next piece, in objects, of what the world's lightmaps have not placed (GLLightmaps::written()).
        std::optional<FrameJob::Piece> placesNext();

        /**
         * @brief Places that piece (GLLightmaps::placeShown()).
         *
         * @return Its objects.
         */
        uint64_t placesRun(uint64_t most);

    private:
        ConstantsInstalled m_constants;  ///< First: everything below may compile a shader.

        Vkm::OpenGL::FrameBuffer m_window;  ///< The window's framebuffer, which the last passes and the editor UI draw into.
        Vkm::OpenGL::InUseRing   m_inUse;   ///< Keeps what the frames leave unused in video memory (docs/render/gpu-memory.md).

        GLFrameTimes m_times;  ///< Of each frame, from beginFrame() until the Engine has presented it.

        GLSpentTextures m_spent;  ///< The textures out of use. Above every member that is lent it, so that it outlives them.

        Vkm::OpenGL::StreamRing m_stream;         ///< Per-frame lists and matrices go up through it. Given more room for a world whose frames may outgrow it (makeStreamRoom()).
        GLAssetPrograms         m_assetPrograms;  ///< Runs the uploads of every mirror, the stand-ins' too.
        GLAssetMirror           m_mirror{m_assetPrograms, m_spent};

        // What draws while the programs compile. After the pages their images are in.
        GLUIPass      m_uiPass;
        GLSplashPass  m_splashPass;
        GLLoadingPass m_loadingPass{m_uiPass};
        ChromeBuilt   m_chromeBuilt;

        uint64_t m_worldEpoch = 0;  ///< Of the world that the GPU caches were built for (onWorldReplaced()).

        GLInstanceBatcher m_opaqueBatcher;
        GLOcclusionCull   m_occlusion;  ///< Culls m_opaqueBatcher on the GPU when the settings ask.

        GLScreenTriangle m_screenTri;
        GLUnitCube       m_unitCube;   ///< Lent to whatever draws a box.

        GLTarget m_sceneHDR{GLTarget::Layout::Scene};  ///< The resolved scene. Without MSAA the geometry passes draw into it.
        GLTarget m_sceneMS{GLTarget::Layout::Scene};   ///< The multisampled scene while MSAA is on, resolved into m_sceneHDR.

        GLTarget m_scratch{GLTarget::Layout::Color};  ///< GLFrameContext::scratch, allocated by its first user.

        GLCamera      m_camera;
        GLWeather     m_weather;
        GLLights      m_lights;

        GLShadowAtlas m_shadowAtlas;
        GLShadowPlan  m_shadowPlan;
        bool          m_layoutRefusedLogged = false;  ///< Whether the atlas refusing the plan was reported.

        GLObjectBuffer m_objects;  ///< Each object's draw data, kept between frames.

        // One compile of each program, lent to the offline renderers and the passes below, which bind references to them.
        GLForwardPrograms   m_forwardPrograms;
        GLShadowPrograms    m_shadowPrograms;
        Vkm::OpenGL::Shader m_skyProgram{"scene/skybox"};
        GLCasterDepth       m_casterDepth{m_shadowPrograms};
        GLSceneCapture      m_sceneCapture;
        GLCaptureShadow     m_volumeShadow{m_casterDepth};  ///< What lights the irradiance volume's captures.
        GLCaptureShadow     m_probeShadow{m_casterDepth};   ///< What lights the reflection probes'.
        GLCubeConvolver     m_cubeConvolver;

        GLIBL         m_ibl;
        GLSky         m_sky{m_cubeConvolver, m_ibl, m_spent};  ///< The sky's one owner: what m_ibl is baked from, and its bake.
        GLSkinPalette m_skinPalette;                           ///< The bone palettes of the world drawn last.
        GLClusterGrid m_clusterGrid;                           ///< The Forward+ grid: which lights and probes reach each cluster, filled by compute.

        GLWater            m_water;            ///< Its block, bodies, swell, ripples, shore and grids.
        GLSnow             m_snow;             ///< Its map and grids, where it lies deep.
        GLLightmaps        m_lightmaps;        ///< The fixed lights' shadows on fixed meshes.
        GLIrradianceVolume m_irradiance;       ///< Baked SH irradiance (GI).
        GLIrradianceBaker  m_irradianceBaker;  ///< Its bake and relight.
        GLLightmapBaker    m_lightmapBaker{m_casterDepth, m_lightmaps};  ///< Fills m_lightmaps when the fixed world changes.
        GLFixedWorld       m_fixedWorld;       ///< The fixed meshes in each bake's region.

        GLProbeManager m_probes{m_sceneCapture, m_probeShadow, m_cubeConvolver, m_ibl, m_spent};  ///< Reflection-probe arrays, their bake and UBO.
        GLFrameReader  m_frameReader;                                                             ///< Frames read back for screenshots.

        FrameKind m_kind   = FrameKind::Empty;  ///< The last frame's; Empty again once its world is replaced.
        bool      m_raises = false;             ///< Whether the last frame raised a world (raises()).
        bool      m_bakes  = false;             ///< Whether it ran the bakes, whose counts readiness() then adds.

        std::optional<uint64_t> m_spentDue;  ///< How many had been added to m_spent by the end of a covered world's captures, which their stage waits to see freed (advance()); none before.

        GLWarming  m_warming;                             ///< What its warming frames drew of a world arriving behind the loading screen.
        GLStandIns m_standIns{m_assetPrograms, m_spent};  ///< The backend's own world, drawn once a run and again when the settings change how its programs draw (GLStandIns::due()), held only while it is drawn.

        bool            m_worldDrawn  = false;  ///< Whether a frame has shown the world this run, or its UI alone (FrameKind::Blank). The stand-ins are owed in play only before.
        RenderReadiness m_standInsOwed;         ///< The stand-ins' progress for readiness(); empty where they are not owed (settle()).
        bool            m_readsWorld  = true;   ///< What the last frame said of the next (RenderReadiness::readsWorld).
        uint64_t        m_saidOf      = 0;      ///< RenderView::worldEpoch of the world it said that of.
        bool            m_worldUnseen = false;  ///< A replaced world no frame has held yet (onWorldReplaced()).

        // Draw buckets of object indices, refilled each frame.
        std::vector<uint32_t> m_opaque;
        std::vector<uint32_t> m_alphaMask;
        std::vector<uint32_t> m_transparent;

        bool m_programsReady = false;  ///< programsReady(), latched.
        bool m_checksSlow    = false;  ///< A program check took longer than a frame's whole work: the driver builds programs on demand.

        // The jobs that work ahead of need, and their lanes. Each lane's GPU work has a GPU clock of its own.
        FrameWork*         m_work      = nullptr;  ///< The last frame's work (RenderView::work), for a preview asked after it.
        const RenderView*  m_lent      = nullptr;  ///< The frame's view, lent to the programs' and m_lane's jobs.
        GLNamedImage*      m_image     = nullptr;  ///< The one imagesNext() named a piece of.
        const GLBakeFrame* m_bakeFrame = nullptr;  ///< The frame the bakes' jobs take their pieces in (runBakes()).
        FrameLane          m_programLane;               ///< The programs' job alone.
        FrameLane          m_imageLane;                 ///< The images' job alone.
        GLGpuTimer         m_assetTimer;
        FrameLane          m_assetLane{&m_assetTimer};  ///< The mirror's jobs, Uploads and Fills, after m_spent.
        GLGpuTimer         m_gpuTimer;
        FrameLane          m_lane{&m_gpuTimer};         ///< The columns', the sky's, the snow's, the stand-ins' and a covered world's.
        GLGpuTimer         m_bakeTimer;
        FrameLane          m_bakeLane{&m_bakeTimer};    ///< The captures': Volume, Lightmaps and Probes.

        // The world's passes, after what they borrow. m_passes holds their order (docs/render/inside.md, "The passes").
        GLDepthPrepass   m_depthPrepass;
        GLResolvePass    m_resolveDepthPass{GLResolvePass::Scope::Geometry};
        GLGTAOPass       m_gtaoPass;
        GLClusterPass    m_clusterPass;
        GLShadowPass     m_shadowPass{m_shadowPrograms};
        GLFogPass        m_fogPass;
        GLAtmospherePass m_atmospherePass;
        GLWaterPass      m_waterPass;
        GLSkyboxPass     m_skyboxPass{m_skyProgram};
        GLForwardPass    m_forwardPass{GLForwardPass::Buckets::Solid, m_forwardPrograms};
        GLForwardPass    m_transparentPass{GLForwardPass::Buckets::Transparent, m_forwardPrograms};
        GLOutlinePass    m_outlinePass;
        GLResolvePass    m_resolveColorPass{GLResolvePass::Scope::Color};
        GLParticlePass   m_particlePass;
        GLWeatherPass    m_weatherPass;
        GLUnderGlassPass m_underGlassPass{m_particlePass, m_depthPrepass};
        GLReflectionPass m_reflectionPass;
        GLDecalPass      m_decalPass;
        GLExposurePass   m_exposurePass;  ///< Auto-exposure: a pass measures; the stops are read as a frame begins.
        GLBloomPass      m_bloomPass;
        GLCompositePass  m_compositePass;
        GLUpscalePass    m_upscalePass;
        GLGridPass       m_gridPass;
        GLDebugDrawPass  m_debugDrawPass;

        const std::array<PassEntry, PASS_COUNT> m_passes;
};

} // namespace Vkm::Engine
