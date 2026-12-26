#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"

#include "asset/gl_texture_pages.h"
#include "base/math/aabb.h"
#include "convention/gl_bindings.h"
#include "core/frame_job.h"
#include "frame/draw/gl_instance_batcher.h"
#include "offline/gl_bake_frame.h"
#include "offline/gl_capture_settle.h"
#include "offline/capture/gl_caster_depth.h"
#include "storage/light/gl_lightmaps.h"
#include "system/render/data/light_data.h"
#include "core/frame/arrival/render_readiness.h"

namespace Vkm::Engine {

class GLAssetMirror;
class GLSpentTextures;
struct RenderObjects;
struct RenderView;

/**
 * @brief Bakes the shadows that fixed meshes cast under each baked light (LightShadows::Baked), and the share of the sky they leave each fixed surface, into the fixed meshes' lightmaps (GLLightmaps); docs/render/lighting-inside.md, "Baked light", says what is baked and when.
 *
 * update() begins a bake, and the captures' lane takes it as pieces (next(), run()). It goes on to its end whatever changes meanwhile: its objects are found by key in each frame's.
 */
class GLLightmapBaker {
    public:
        /// How shaders/opengl/offline/lightmap/shadow tells a light's kinds and the sky apart (LIGHTMAP_KIND_* there).
        enum class LightKind : int {
            Sun,
            Spot,
            Point,
            Sky,
            Count
        };

        static constexpr uint32_t MOST_PAGES     = GLTexturePages::MOST_LAYERS / (GLLightmaps::layerOf(GLLightmaps::CHANNELS - 1) + 1);  ///< The pages one array holds, whatever channels are baked.
        static constexpr uint32_t MAP_SIDE       = 4096;  ///< The longest side of a map: one that would need more takes a coarser texel.
        static constexpr uint32_t GUTTER         = 2;     ///< Texels a receiver's square keeps clear at its rim, which the spread fills.
        static_assert(GUTTER >= (1u << (GLLightmaps::LEVELS - 1)), "a far level reads one square");
        static constexpr int      DILATE_PASSES  = GUTTER << (GLLightmaps::LEVELS - 1);  ///< Texels the receivers are spread past their charts: the gutter's, in the last level.
        static constexpr uint32_t SKY_DIRECTIONS = 96;  ///< The directions the sky is baked from, spread evenly over the dome.
        static constexpr uint32_t LAYERS         = 6;   ///< The layers of a point light's maps, a face each, and of the sky's, a direction each.
        static_assert(SKY_DIRECTIONS % LAYERS == 0, "the sky's drawings are whole");
        static constexpr uint32_t PLAN_PARTS     = 4;                                 ///< The parts of a whole bake's plan, a piece each.
        static constexpr uint32_t BAND_ROWS      = GLBindings::ComputeGroups::IMAGE;  ///< The rows of a band, the programs' group's: a piece takes whole bands, so none bakes a row twice.

    public:
        /**
         * @brief Compile the bake's programs, drawing the lights' maps through @p casters and the receivers into @p lightmaps.
         *
         * @param casters   The backend's caster drawing, outliving this baker.
         * @param lightmaps What the bake fills, the backend's, outliving this baker.
         */
        GLLightmapBaker(GLCasterDepth& casters, GLLightmaps& lightmaps);
        ~GLLightmapBaker();

        GLLightmapBaker(const GLLightmapBaker& other) = delete;
        GLLightmapBaker& operator=(const GLLightmapBaker& other) = delete;

        GLLightmapBaker(GLLightmapBaker && other) = delete;
        GLLightmapBaker& operator=(GLLightmapBaker && other) = delete;

    public:
        /**
         * @brief Begin the bake that the lightmaps need when none is under way.
         *
         * In play lightmaps never baked need one once the whole fixed world is up (GLFixedWorld::isUp). Those baked before need one once the fixed world or the detail changed and rested (CaptureSettle), or a bake of some channels alone once a light changed and rested. Behind the loading screen it begins only what arrive() asked for, at rest or not.
         *
         * @param frame The frame: its objects, its lights and its fixed world.
         */
        void update(const GLBakeFrame& frame);

        /**
         * @brief The bake's next piece; none while no bake is under way.
         *
         * @param frame The frame update() saw.
         */
        std::optional<FrameJob::Piece> next(const GLBakeFrame& frame);

        /**
         * @brief Take next()'s piece, as many of its units as @p most allows.
         *
         * @param frame The frame update() saw.
         * @param most  The units it may take, next()'s least at the fewest.
         * @return The units it took.
         */
        uint64_t run(const GLBakeFrame& frame, uint64_t most);

        /**
         * @brief Use each of the bake's programs once, on targets of a texel.
         *
         * @param frame     The frame the stand-ins draw (GLStandIns).
         * @param receivers Its objects drawn as receivers, by index.
         */
        void warm(const GLBakeFrame& frame, const std::vector<uint32_t>& receivers);

        /**
         * @brief The parts of the bake's plan taken.
         *
         * For tests.
         */
        uint32_t plannedParts() const { return m_planned; }

        /// Texels a meter of the lightmaps shown or being baked; less than asked when the pages' layers would not hold them.
        float detail() const { return m_layout.detail; }

        /// Whether a bake is under way, or owed: the fixed world, the detail or a light changed, the world and the detail at rest or not.
        bool pending() const { return m_baking || m_bakedFrom != m_settle.last() || m_dueChannels != 0; }

        /**
         * @brief How far the lightmaps' work has come, for RenderReadiness.
         *
         * @return The bake under way's layers opened and leveled, its map layers drawn and its rows shaded; one while it is planned or due; none else.
         */
        RenderReadiness progress() const;

        /// Whether the lightmaps' work rests: no bake under way or owed, and each light that has a channel shown in it as it stands.
        bool resting() const;

        /// Drop a bake under way and what the last world was owed, hand what it drew with to @p spent, and bake the next world, whatever it is made from.
        void invalidate(GLSpentTextures& spent);

        /**
         * @brief Ask for what the lightmaps lack of the world that came up behind the loading screen, as the next update() finds it.
         *
         * A bake under way starts over.
         */
        void arrive() { m_due = ArrivalDue::Asked; }

        /// How much is left of what arrive() asked for, in progress()'s units; 0 once it is done.
        uint32_t arrivalLeft() const;

    private:
        /// A receiver, as the plan's first part found it.
        struct Square {
            uint64_t   key    = 0;     ///< RenderObjects::keys.
            glm::mat4  model{1.0f};
            Math::AABB bounds;
            float      length = 0.0f;  ///< Meters a side of a square as large as its surface.
            uint32_t   least  = 0;     ///< GLMesh::lightmapLeast.
            uint32_t   side   = 0;     ///< Texels, its gutter with them.
            float      texel  = 0.0f;  ///< Meters.
        };

        /// Rows of a page that receivers of one cell take.
        struct Run {
            uint32_t              page   = 0;
            uint32_t              from   = 0;  ///< The first row.
            glm::uvec2            held{0u};    ///< The texels its receivers take, from that row's first.
            Math::AABB            bounds = Math::AABB::empty();
            std::vector<uint64_t> receivers;   ///< By key.
        };

        /// Receivers near one another, which the sun and the sky light through maps of their own.
        struct Cell {
            Math::AABB bounds   = Math::AABB::empty();
            float      texel    = 0.0f;  ///< Of its receivers, meters.
            uint32_t   firstRun = 0;
            uint32_t   endRun   = 0;
        };

        /// Where a whole bake put the receivers.
        struct Layout {
            float             detail = 0.0f;  ///< Texels a meter.
            uint32_t          pages  = 0;
            std::vector<Cell> cells;
            std::vector<Run>  runs;
        };

        /// A light of the frame whose shadows are baked, by slot.
        struct Watched {
            uint32_t                slot    = 0;
            uint32_t                light   = 0;      ///< Its place in the frame's lights.
            CaptureSettle<uint64_t> rest;             ///< GLLightmaps::shapeOf.
            int                     channel = -1;     ///< The last it had.
            bool                    placed  = false;  ///< Whether it has that channel now.
            bool                    told    = false;  ///< Whether the log named it as finding no channel.
        };

        /// A light that the bake takes, or the sky.
        struct Planned {
            LightData light;
            int       channel = GLLightmaps::SKY;
            LightKind kind    = LightKind::Sky;
        };

        /// One drawing of maps: a lamp's, a sun's over a cell, or LAYERS of the sky's directions over a cell.
        struct Drawing {
            uint32_t light = 0;  ///< In m_plan.
            uint32_t cell  = 0;
            uint32_t first = 0;  ///< The first of the directions.
        };

        /// A run shaded from a drawing's maps.
        struct Step {
            uint32_t drawing = 0;
            uint32_t run     = 0;
        };

        /// The maps of the walk's drawing.
        struct Maps {
            std::array<glm::mat4, LAYERS> viewProj{};    ///< Each layer's, through GLDepth::shadowProjection.
            uint32_t                      side  = 0;
            float                         texel = 0.0f;  ///< Meters; a lamp's at a meter from it.
            float                         depth = 0.0f;  ///< Meters its depth spans.
            float                         reach = 0.0f;  ///< Texels a search and a filter may take at the most.
        };

        /// What keys stand for in a frame's objects.
        struct Indices {
            std::optional<uint64_t> serial;  ///< m_indexSerial they are of; none before the first look.
            std::vector<uint32_t>   of;
        };

        /// The kinds of the bake's pieces, in the order a bake meets them.
        enum class Part : uint8_t {
            Plan,       ///< A part of the plan (plan()).
            Begin,      ///< The set begun, its pages made.
            Place,      ///< Its objects' places.
            Scratch,    ///< One of the bake's own targets made.
            Open,       ///< A layer of a page opened (openLayer()).
            Look,       ///< A drawing's views and casters found, a layer each.
            Maps,       ///< Its maps made.
            Layer,      ///< Its maps cleared.
            Casters,    ///< Casters drawn into them, layer after layer.
            Clear,      ///< Bands of a run's scratch cleared.
            Receivers,  ///< Its receivers drawn into it.
            Spread,     ///< Bands of a pass of their spread.
            Shade,      ///< Bands of its texels shaded.
            Levels,     ///< Layers' further levels made, the set shown after the last.
        };

        // The meters of the job's pieces (FrameJob::Piece::meter), by phase.
        static constexpr uint8_t PLAN_METER      = 0;   ///< Parts of the plan.
        static constexpr uint8_t MAKE_METER      = 1;   ///< Targets made, a target a unit.
        static constexpr uint8_t PLACE_METER     = 2;   ///< Objects placed, a piece GLHeldObjects' PIECE.
        static constexpr uint8_t OPEN_METER      = 3;   ///< A whole bake's layers opened, cleared lit.
        static constexpr uint8_t COPY_METER      = 4;   ///< A partial bake's, the shown ones copied in.
        static constexpr uint8_t LOOK_METER      = 5;   ///< Fixed casters each layer's are found among.
        static constexpr uint8_t CLEAR_METER     = 6;   ///< Bytes of maps or of the scratch cleared.
        static constexpr uint8_t CASTERS_METER   = 7;   ///< Casters' triangles drawn into a map.
        static constexpr uint8_t RECEIVERS_METER = 8;   ///< Texels of the receivers' squares drawn into the scratch.
        static constexpr uint8_t SPREAD_METER    = 9;   ///< Texels of a pass of the spread.
        static constexpr uint8_t SUN_METER       = 10;  ///< Texels shaded by the sun,
        static constexpr uint8_t LOCAL_METER     = 11;  ///< by a spot or a point light,
        static constexpr uint8_t SKY_METER       = 12;  ///< and by six directions of the sky.
        static constexpr uint8_t LEVELS_METER    = 13;  ///< Layers leveled.

    private:
        /// Note the frame's baked lights, each as it stands.
        void watchLights(const RenderView& view);

        /// Note the channels due a bake of their own: none while the shown set is of another world, or has no page.
        void judgeLights(const RenderView& view, bool atRest);

        /**
         * @brief Give each watched light a channel that no light it meets has, and note the channels to bake (m_dueChannels).
         *
         * The lights take one by slot, each its last or the first that is free. One that finds none is lit live, and named once in the log.
         *
         * @param view      The frame's lights.
         * @param overShown Whether one that the shown set shows as it stands keeps its channel, before the rest.
         * @param atRest    Whether one that has not settled waits.
         */
        void assignChannels(const RenderView& view, bool overShown, bool atRest);

        /// The channel @p light may take, -1 for none.
        int freeChannel(const RenderView& view, const Watched& light) const;

        /// Begin a bake of the world as last seen, whole or of m_dueChannels alone as @p partial says.
        void begin(bool partial);

        /**
         * @brief Take the plan's next part: the receivers' squares, their places, the index of the fixed objects, the lights and the walk.
         *
         * Places that pass an array's layers are taken again at half the detail. A partial bake's receivers lie where the shown set's do, so its plan begins at the index.
         *
         * @param frame The frame: its objects, its lights, and the meshes and materials they draw.
         */
        void plan(const GLBakeFrame& frame);

        /// List the receivers into m_squares, sized at the scene's detail.
        void listSquares(const RenderView& view, const GLAssetMirror& mirror);

        /// Size each of m_squares by its surface at m_layout.detail.
        void sizeSquares();

        /// Part m_squares into cells and place them on MOST_PAGES pages at the most, and return how many were left without a place.
        uint32_t layOut();

        /**
         * @brief Place a cell's receivers on shelves across the pages, the tallest first, from a shelf of their own.
         *
         * @param from The cell's first receiver in m_squares.
         * @param end  Past its last.
         * @param cell Its bounds and texel.
         * @param y    The row the last shelf begins at.
         * @param row  The last shelf's height.
         * @return Whether the pages held them all.
         */
        bool placeCell(std::vector<Square>::iterator from, std::vector<Square>::iterator end, Cell cell, uint32_t& y, uint32_t& row);

        /// Index the fixed objects of @p scene by key.
        void index(const RenderObjects& scene);

        /// Keep the index as @p scene has the objects.
        void follow(const RenderObjects& scene);

        /// Plan the lights whose channels are baked, the sky where the bake is whole, and the walk over them.
        void planWalk(const RenderView& view, bool covered);

        /// Add a drawing to the walk, and a step of it for each of the runs [@p first, @p end) that @p reached says it lights.
        template <typename Reached>
        void addDrawing(const Drawing& drawing, uint32_t first, uint32_t end, const Reached& reached);

        /// The kind of the bake's next piece, taking as they are met the moves that take no work.
        Part nextPart(const RenderObjects& scene);

        /// Go to the walk's next step.
        void advance();

        /// The meter of @p part's pieces.
        uint8_t meterOf(Part part) const;

        /// The units of the least piece of @p part, the next.
        uint64_t leastOf(const GLBakeFrame& frame, Part part);

        /// The walk's drawing,
        const Drawing& drawing() const { return m_drawings[m_steps[m_step].drawing]; }

        /// what it is of,
        const Planned& planned() const { return m_plan[drawing().light]; }

        /// and the run its step shades.
        const Run& run() const { return m_layout.runs[m_steps[m_step].run]; }

        /// The texels of object @p o's square, one at least.
        uint64_t squareTexels(const GLBakeFrame& frame, uint32_t o) const;

        /// Find each layer's view and casters of the walk's drawing, answering the casters looked through.
        uint64_t look(const RenderObjects& scene);

        /// Go past the drawing's layers whose casters are all drawn, answering whether one is left.
        bool castersLeft(const RenderObjects& scene);

        /**
         * @brief Look over a cell from far above: a square map along @p travels, over the cell and as far past it as the shade that falls on it spreads.
         *
         * The sky's depth is the cell's own: what stands above it is drawn at its top (GL_DEPTH_CLAMP), as no caster's distance is asked.
         *
         * @param travels The way the light travels.
         * @param source  The tangent of its source's angular radius.
         * @param cell    The cell looked over.
         * @param scene   The frame's objects.
         */
        void lookOver(const glm::vec3& travels, float source, const Cell& cell, const RenderObjects& scene);

        /// Look from a lamp: its one map, or a face of its cube; a face after the first takes the first's casters.
        void lookFrom(const LightData& light, const RenderObjects& scene);

        /// @p keys' indices in @p scene, of those still there.
        const std::vector<uint32_t>& indicesOf(const RenderObjects& scene, const std::vector<uint64_t>& keys, Indices& kept);

        /// Whether the bake's own targets are made.
        bool scratchMade() const;

        /// Make the next of them not made.
        void makeScratch();

        /// The layers of the bake's pages, all told.
        uint32_t layerCount() const { return m_layout.pages * m_pageLayers; }

        /// Open the next of them: lit for a whole bake; for a partial one a copy of the shown set's, but for a channel baked again, left lit.
        void openLayer();

        /// Whether the maps made are as the walk's drawing needs them.
        bool mapsFit() const;

        /// Make them so; the last go to @p spent.
        void makeMaps(GLSpentTextures& spent);

        /// The bytes of a layer of the maps.
        uint64_t layerBytes() const;

        /// The bytes of a row of the scratch, @p width texels.
        uint64_t scratchRowBytes(uint32_t width) const;

        /// Clear the walk's drawing's maps, answering their bytes.
        uint64_t clearMaps();

        /// Draw the walk's drawing's next casters, layer after layer, as many as @p most triangles hold, one at least, answering their triangles.
        uint64_t drawCasters(const GLBakeFrame& frame, uint64_t most);

        /// Clear the walk's run's scratch's next bands, as many as @p most bytes hold, one at least, answering their bytes.
        uint64_t clearBand(uint64_t most);

        /// Draw the walk's run's next receivers, as many as @p most texels of their squares hold, one at least, answering their texels.
        uint64_t drawReceivers(const GLBakeFrame& frame, uint64_t most);

        /// Spread the next bands of the walk's spread passes, as many as @p most texels hold, one at least, answering their texels.
        uint64_t spreadBand(uint64_t most);

        /// Shade the walk's run's next bands, as many as @p most texels hold, one at least, answering their texels.
        uint64_t shadeBand(uint64_t most);

        /// Make the further levels of the bake's next layers, @p most at the most, and after the last show the set, answering the layers leveled.
        uint64_t finish(const GLBakeFrame& frame, uint64_t most);

        /// Give the shadow program what the walk's step is shaded by.
        void passUniforms();

        /**
         * @brief Spread a band's receivers a texel further past their charts, in place.
         *
         * @param position Where each texel lies, and which pass covered it.
         * @param normal   Which way each faces.
         * @param held     The texels a pass covers.
         * @param pass     Which of DILATE_PASSES, from 1.
         * @param from     The band's first row.
         * @param rows     Its rows.
         */
        void spread(
            const Vkm::OpenGL::Texture& position,
            const Vkm::OpenGL::Texture& normal,
            const glm::uvec2& held,
            int pass,
            uint32_t from,
            uint32_t rows
        );

        /// Draw into scratch of where each texel lies, @p position, and which way it faces, @p normal.
        void bindScratch(const Vkm::OpenGL::Texture& position, const Vkm::OpenGL::Texture& normal);

        /**
         * @brief Bake @p rows rows, @p width texels each, from the shadow program's origin.
         *
         * @param position Where each texel lies.
         * @param normal   Which way each faces.
         * @param maps     The light's maps.
         * @param pages    The set's pages, the layer of the light or the sky written.
         * @param skyLeft  The sky each texel has left; null for a partial bake's, which bakes no sky.
         */
        void shade(
            const Vkm::OpenGL::Texture& position,
            const Vkm::OpenGL::Texture& normal,
            const Vkm::OpenGL::Texture& maps,
            const Vkm::OpenGL::Texture& pages,
            const Vkm::OpenGL::Texture* skyLeft,
            uint32_t width,
            uint32_t rows
        );

        /**
         * @brief Draw receivers into where each texel lies and faces.
         *
         * @param frame     The frame: its objects and their draws, and what they draw through.
         * @param position  Where each texel lies, drawn.
         * @param normal    Which way each faces, drawn.
         * @param from      The page's row the targets' first is.
         * @param receivers As indices in this frame's objects.
         */
        void rasterReceivers(
            const GLBakeFrame& frame,
            const Vkm::OpenGL::Texture& position,
            const Vkm::OpenGL::Texture& normal,
            uint32_t from,
            const std::vector<uint32_t>& receivers
        );

        /// Let go of the bake's targets, into @p spent.
        void releaseScratch(GLSpentTextures& spent);

    private:
        Vkm::OpenGL::Shader        m_raster;  ///< shaders/opengl/offline/lightmap/raster
        Vkm::OpenGL::ComputeShader m_dilate;  ///< shaders/opengl/offline/lightmap/dilate
        Vkm::OpenGL::ComputeShader m_shadow;  ///< shaders/opengl/offline/lightmap/shadow

        Vkm::OpenGL::FrameBuffer              m_scratchTarget{"lightmap_baker.scratchTarget"};  ///< Draws into the position and normal textures.
        Vkm::OpenGL::FrameBuffer              m_pageTarget{"lightmap_baker.pageTarget"};        ///< Clears a layer of the pages or of the sky left. Nothing else is attached, as a clear covers only what every attachment holds.
        Vkm::OpenGL::FrameBuffer              m_mapTarget{"lightmap_baker.mapTarget"};          ///< Draws into a layer of the maps.
        std::unique_ptr<Vkm::OpenGL::Texture> m_position;                                       ///< A run's texels' positions and normals.
        std::unique_ptr<Vkm::OpenGL::Texture> m_normal;
        std::unique_ptr<Vkm::OpenGL::Texture> m_maps;                                           ///< The walk's drawing's, a layer a view.
        std::unique_ptr<Vkm::OpenGL::Texture> m_skyLeft;                                        ///< The sky each texel has left as the directions take their shares, finer than the pages keep it: R16F, a layer a page.

        GLInstanceBatcher m_batcher;    ///< The receivers, grouped.
        GLCasterDepth&    m_casters;    ///< Draws the lights' maps; the backend's.
        GLLightmaps&      m_lightmaps;  ///< What the bake fills; the backend's.

        // The bake under way: its plan, and how far it has come.
        bool                 m_baking       = false;
        bool                 m_partial      = false;  ///< Whether it bakes some channels alone, over the shown set.
        uint32_t             m_planned      = 0;      ///< The plan's parts taken.
        bool                 m_begun        = true;   ///< Whether the planned set has begun.
        Layout               m_layout;                ///< Its receivers, or with none under way the shown set's.
        std::vector<Planned> m_plan;
        std::vector<Drawing> m_drawings;
        std::vector<Step>    m_steps;
        uint32_t             m_pageLayers   = 1;      ///< The layers a page takes (GLLightmaps::pageLayers()).
        uint32_t             m_opened       = 0;      ///< Its pages' layers opened,
        uint32_t             m_leveled      = 0;      ///< and leveled.
        uint32_t             m_done         = 0;      ///< The units of progress() taken,
        uint32_t             m_total        = 0;      ///< of these.
        uint32_t             m_receivers    = 0;      ///< Receivers placed, for the log.
        uint32_t             m_frames       = 0;      ///< Frames it has taken.
        double               m_started      = 0.0;    ///< Seconds the planning began at, steady clock.

        // The walk: its step, then that one's drawing's maps and its run's scratch.
        uint32_t              m_step         = 0;
        Maps                  m_view;
        std::array<std::vector<uint64_t>, LAYERS> m_layerCasters;  ///< Each layer's casters, by key.
        std::array<Indices, LAYERS>               m_casterIndices;
        uint32_t              m_layer        = 0;      ///< The drawing's layers drawn.
        bool                  m_looked       = false;  ///< Whether its views are found,
        bool                  m_mapsCleared  = false;  ///< whether its maps are cleared,
        uint32_t              m_casterAt     = 0;      ///< and the next layer's next caster.
        bool                  m_casts        = false;  ///< Whether any of the drawing's layers has a caster.
        int64_t               m_runDrawn     = -1;     ///< The run the scratch shows; -1 none.
        Indices               m_receiverIndices;
        uint32_t              m_cleared      = 0;      ///< The run's rows of scratch cleared,
        uint32_t              m_receiverAt   = 0;      ///< its next receiver to draw,
        int                   m_spread       = 0;      ///< and its spread's passes done, the next from m_row.
        uint32_t              m_row          = 0;      ///< The next row of texels, to spread or to shade.

        std::unordered_map<uint64_t, uint32_t> m_indexOf;              ///< Key -> this frame's object index, of the objects fixed as the bake was planned.
        uint64_t                               m_indexSerial = 0;      ///< RenderObjects::serial it is kept as of.
        bool                                   m_indexed     = false;  ///< Whether the bake under way has made it.
        std::vector<Square>                    m_squares;              ///< The plan's receivers, until they are laid out.
        GLLightmaps::Places                    m_places;               ///< Their places, until the set begins.
        std::vector<GLLightmaps::BakedLight>   m_channels;             ///< The lights' channels, until the set begins.
        std::vector<uint32_t>                  m_chunk;                ///< The casters or receivers a piece draws.

        CaptureSettle<uint64_t> m_settle;     ///< The fixed world and the detail.
        std::optional<uint64_t> m_bakedFrom;  ///< What the last bake begun is made from; none before the first.

        std::vector<uint32_t> m_lights;           ///< GLLightmaps::bakedLights.
        std::vector<Watched>  m_watched;          ///< One for each of m_lights.
        std::vector<Watched>  m_watchedBefore;    ///< The last frame's.
        uint32_t              m_dueChannels = 0;  ///< The channels due a bake of their own, a bit each.

        ArrivalDue m_due = ArrivalDue::None;  ///< What the world that came up behind the loading screen is owed.
};

} // namespace Vkm::Engine
