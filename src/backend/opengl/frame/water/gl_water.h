#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "vkm_opengl/buffer/block.h"
#include "vkm_opengl/core/gl.h"
#include <glm/glm.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/buffer/stream_ring.h"
#include "vkm_opengl/shader/compute_shader.h"
#include "vkm_opengl/shader/shader.h"
#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/texture.h"
#include "vkm_opengl/vertex/vertex_array.h"

#include "asset/gl_mesh_pool.h"
#include "convention/gl_bindings.h"
#include "frame/draw/gl_instance_batcher.h"
#include "base/math/aabb.h"
#include "core/frame/water/iced_water.h"
#include "core/frame/water/swell.h"
#include "debug/error/fault_latch.h"
#include "ecs/settings/wave_settings.h"
#include "resource/asset/material_asset.h"

namespace Vkm::Engine {

class GLAssetMirror;
class GLObjectBuffer;
class GLSkinPalette;
class GLSpentTextures;
struct RenderObjects;
struct RenderView;
struct WaveFrame;

constexpr int RIPPLE_FIELDS     = 3;  ///< The ripples' repeating fields, longest ripples first.
constexpr int RIPPLE_FIELD_SIZE = 2 * GLBindings::ComputeGroups::RIPPLE_FFT;  ///< Texels across a ripple field: a thread for each two (shaders/opengl/scene/water/ripples/ripples.glsl).

static_assert(RIPPLE_FIELDS == 3, "WaveBlock packs a field's repeat and band into xyz of a vec4");
static_assert(
    SWELL_FIELD == 2 * GLBindings::ComputeGroups::SWELL_FFT,
    "A swell line's transform takes a butterfly a thread (shaders/opengl/scene/water/swell/swell.glsl)"
);
static_assert(MAX_SWELL_CASCADES <= 3, "WaveBlock packs a cascade's size into xyz of a vec4");

/**
 * @brief The WaveBlock, as shaders/opengl/include/waves.glsl reads it in std140.
 */
struct WaveUBO {
    glm::vec4 place;                                 ///< xy = the center on the XZ plane, z = calm radius, w = still radius.
    glm::vec4 detail;                                ///< xy = the maps' drift in repeats, z = repeats a meter, w = swell cascades.
    glm::vec4 squeeze;                               ///< x = a squeeze (1 - the Jacobian) the waves' crests rarely pass, y = ripple fields (0 none), z = the waves' significant height, w = the squeeze the ripples rarely add.
    glm::vec4 tiles;                                 ///< xyz = repeats a meter of the long, middle and short ripples' fields; w unused.
    glm::vec4 bands;                                 ///< xyz = the lowest wavenumber of each ripple field, w = the highest of the last.
    glm::vec4 spectrum;                              ///< x = JONSWAP's peak, radians a second; y = its alpha g^2; z = depth, 0 deep; w = height scale.
    glm::vec4 spread;                                ///< xy = the way the waves roll, unit; z = the spread's power s; w = what makes it one round the circle.
    glm::vec4 rippling;                              ///< x = how far through their loop, 0..1; y = radians a second a loop's turn; z = choppiness; w = seed.
    glm::vec4 swell;                                 ///< xyz = meters across each swell cascade, w = how far through the loop, 0..1.
    glm::vec4 surges[2 * WaveSettings::MAX_SURGES];  ///< A surge takes two vec4s: center and direction; then height (0 none), half its width along its roll, half its length along its crest.
};

/// WaterBody in shaders/opengl/include/waves.glsl, in std430.
struct WaterBodyGPU {
    glm::vec4 shares;  ///< x = of the waves, y = of the ripples, z = flow along +U in m/s, w = foam.
    glm::vec4 shore;   ///< x = meters of waterline foam, y = how far it is frozen over (IcedWater); zw unused.
};

/**
 * @brief A water with waves as the eye draws it: a grid laid level at the top of its mesh's box, as fine as the waves ask, made from gl_VertexID and gl_InstanceID alone (shaders/opengl/include/water_grid.glsl).
 */
struct WaterGrid {
    uint32_t       object = 0;  ///< Its index in RenderObjects.
    MaterialHandle material;
    glm::vec4      area{0.0f};  ///< In the mesh's own space: xy its least X and Z, zw how far it reaches along them.
    glm::uvec2     cells{0u};   ///< Cells along X and Z.
    float          level = 0.0f;  ///< The height it lies at, in the mesh's own space.
    bool           mirrored = false;  ///< Its model mirrors it, which turns its winding.
};

/// The backend's parts that GLWater::prepare() draws through, lent for the call.
struct WaterDrawing {
    const GLAssetMirror&     mirror;
    Vkm::OpenGL::StreamRing& stream;       ///< GLFrameContext::stream.
    GLSpentTextures&         spent;        ///< GLFrameContext::spent.
    const GLObjectBuffer&    objects;
    const GLSkinPalette&     skinPalette;
};

/**
 * @brief The frame's water: the waves' block, each Water's values, the swell, the ripples, the shore that waterlines foam by, and the grids the waves are drawn on.
 */
class GLWater {
    public:
        static constexpr float    SHORE_NOTHING   = 10000.0f;  ///< The shore where nothing lies under the water, past any reach; SHORE_NOTHING in the shaders too.
        static constexpr uint32_t MOST_GRID_CELLS = 1024;      ///< The most cells along a side of a water grid; a larger water's cells widen, with a warning.

    public:
        GLWater();
        ~GLWater();

        GLWater(const GLWater& other) = delete;
        GLWater& operator=(const GLWater& other) = delete;

        GLWater(GLWater && other) = delete;
        GLWater& operator=(GLWater && other) = delete;

    public:
        /**
         * @brief Whether the eye draws @p object on a grid (WaterGrid): water with a share of the waves.
         *
         * @param objects The frame's objects.
         * @param object  Its index in @p objects.
         * @return True for water with waves.
         */
        static bool onGrid(const RenderObjects& objects, uint32_t object);

        /**
         * @brief The frame's water work: find what water the frame draws, upload its block and bodies, and draw the swell, the ripples and the shore it needs.
         *
         * @param view    Its waves, objects, camera and seconds.
         * @param listed  The objects the frame draws: the camera's, or a slice.
         * @param drawing What the work draws through.
         */
        void prepare(
            const RenderView& view,
            const std::vector<uint32_t>& listed,
            const WaterDrawing& drawing
        );

        /// Whether the frame draws any water: whether bind() has anything to give.
        bool shown() const { return m_shown; }

        /**
         * @brief Forget the ripples and the shore, for another world: the next frame with water draws both whole.
         *
         * The swell goes by Swell::version.
         */
        void forget();

        /// The frame's waters that take waves, drawn on their grids.
        const std::vector<WaterGrid>& grids() const { return m_grids; }

        /**
         * @brief Hand everything water reads to @p program: the block, the bodies, the swell, the ripples and the shore.
         *
         * @param program A water program, bound.
         */
        void bind(Vkm::OpenGL::Shader& program) const;

        /**
         * @brief Draw @p grid with @p program, bound and given bind().
         *
         * @param grid    One of grids().
         * @param program A water program.
         */
        void drawGrid(const WaterGrid& grid, Vkm::OpenGL::Shader& program) const;

        /**
         * @brief Upload @p waves as the WaveBlock and bind it.
         *
         * With no swell, water lies still but for its surges.
         *
         * @param waves    The frame's waves, surges, ripples and map drift.
         * @param rippling Whether the block holds the ripples: water is drawn and the wind raises any.
         */
        void upload(const WaveFrame& waves, bool rippling);

        /**
         * @brief Draw @p waves' swell at their moment into SSBO_SWELL, and bind it.
         *
         * @param waves The waves, their block uploaded. Ones with no swell draw nothing.
         */
        void drawSwell(const WaveFrame& waves);

    private:
        /// The water a frame foams the waterlines of: where it rests and its share of the waves; no waterline for none.
        struct Shore {
            float level     = 0.0f;  ///< World height it rests at.
            float waterline = 0.0f;  ///< Meters of foam where it meets what stands in it (Water::waterline).
            float waves     = 0.0f;  ///< Its share of the waves (Water::waves).
        };

        /// The square of sea ahead of the eye the shore is captured over, and the heights it spans.
        struct ShoreSquare {
            glm::vec2 middle{0.0f};   ///< On the XZ plane, snapped to whole texels.
            float     top    = 0.0f;  ///< The highest the water reaches.
            float     bottom = 0.0f;  ///< SHORE_DEPTH under its lowest.
            glm::vec4 area{0.0f};     ///< xy its corner (least X, most Z), z its edge, w 1.
        };

        /// Upload what the frame draws water with, and draw its swell, ripples and shore: the swell while @p swelling, the shore of @p shore while it has a waterline.
        void drawMaps(const RenderView& view, bool swelling, const Shore& shore, const WaterDrawing& drawing);

        /// Write each Water's values into @p stream and bind them.
        void uploadBodies(const std::vector<IcedWater>& waters, Vkm::OpenGL::StreamRing& stream);

        /// Lay out the grid of object @p object over @p box, its mesh's, at @p spacing meters between vertices.
        void layGrid(const RenderObjects& objects, uint32_t object, const Math::AABB& box, float spacing);

        /// Forget, and let go of every map, for a scene with no water (docs/render/gpu-memory.md): its textures to @p spent, its buffers to @p stream.
        void release(Vkm::OpenGL::StreamRing& stream, GLSpentTextures& spent);

        /// Make the ripples' textures, where none are held: when the scene has water.
        void makeFields();

        /**
         * @brief Draw each ripple field that is due, or all three after a frame with no ripples or one that says no time passed.
         *
         * Each field runs a third of a draw behind the one before.
         */
        void drawRipples(float seconds);

        /// Draw one ripple field and its levels.
        void drawField(uint32_t field);

        /// Capture the shore of @p shore over the square of sea ahead of the frame's camera, CAPTURE_RATE times a second; a frame saying no time has passed captures.
        void captureShore(const RenderView& view, const Shore& shore, const WaterDrawing& drawing);

        /// Make the shore's textures and targets, where none are held: when a shore is captured.
        void makeShoreTextures();

        /// The square ahead of the eye @p shore is captured over.
        static ShoreSquare shoreSquare(const RenderView& view, const Shore& shore);

        /// Gather what lies over @p square into m_shoreObjects: all but water and the cut-outs.
        void gatherShoreObjects(
            const RenderObjects& objects,
            const ShoreSquare& square,
            const GLAssetMirror& mirror
        );

        /// Looking straight down on @p square from over all of m_shoreObjects, screen up toward -Z.
        glm::mat4 shoreLook(const ShoreSquare& square) const;

        /// Draw the water's height over @p square, which the depths' draw reads in place of the sum.
        void drawShoreHeight(const ShoreSquare& square, const Shore& shore);

        /// Draw m_shoreObjects looking down on @p square: the topmost under the water, and the lowest over it.
        void drawShoreDepths(const ShoreSquare& square, const Shore& shore, const WaterDrawing& drawing);

        /// Transform the depths into how far each point is from what breaks the water, a row then a column at a time, and place the shore.
        void measureShore(const ShoreSquare& square, const Shore& shore);

    private:
        static constexpr float FIELD_RATE   = 60.0f;  ///< The most draws a second of each ripple field.
        static constexpr float CAPTURE_RATE = 30.0f;  ///< Shore captures a second.

        // The block, the bodies, and what the frame draws of them.
        Vkm::OpenGL::Block<WaveUBO> m_block{"waves"};
        float                       m_rippleSlope    = 0.0f;     ///< The ripples' slope deviation, and the spectrum and band it was summed for.
        glm::vec4                   m_rippleSpectrum = glm::vec4(-1.0f);
        glm::vec4                   m_rippleBands    = glm::vec4(-1.0f);
        std::vector<WaterBodyGPU>   m_packed;                    ///< This frame's bodies, as the shaders read them.
        Vkm::OpenGL::BufferSpan     m_bodies;                    ///< Where they went up this frame.
        bool                        m_shown          = false;
        std::vector<WaterGrid>      m_grids;
        FaultLatch                  m_widened;                   ///< A water wider than MOST_GRID_CELLS of the spacing its waves ask.
        std::optional<WaveShape>    m_spaced;                    ///< The waves the grids' spacing was worked out for.
        float                       m_spacing        = 1.0f;     ///< Meters between a grid's vertices: half the swell's shortest wave.
        const RenderObjects*        m_objects        = nullptr;  ///< The frame's, which drawGrid() reads models from.
        GLRestVertices              m_restVertices;              ///< A grid's draws make their own vertices, with programs that also draw meshes.

        // The swell.
        Vkm::OpenGL::ComputeShader           m_swellRows;
        Vkm::OpenGL::ComputeShader           m_swellColumns;
        std::unique_ptr<Vkm::OpenGL::Buffer> m_swellSpectrum;       ///< As made (Swell::version).
        std::unique_ptr<Vkm::OpenGL::Buffer> m_swell;               ///< Its grids and foam.
        uint64_t                             m_swellVersion = 0;
        double                               m_foamTime     = 0.0;  ///< WaveSurface::time at the last draw.
        bool                                 m_swelled      = false;

        // The ripples.
        Vkm::OpenGL::ComputeShader            m_ripples;
        Vkm::OpenGL::ComputeShader            m_ripplesColumns;
        Vkm::OpenGL::ComputeShader            m_ripplesDown;
        std::unique_ptr<Vkm::OpenGL::Texture> m_rows;         ///< RGBA32F: the fields transformed along X alone.
        std::unique_ptr<Vkm::OpenGL::Texture> m_fields;       ///< A layer a ripple field, its levels down to two texels.
        bool                                  m_rippled = false;
        std::array<float, RIPPLE_FIELDS>      m_fieldsDue{};  ///< Each field's draws due since its last, by the seconds gone; drawn from half of one.

        // The shore and its capture.
        Vkm::OpenGL::Shader                     m_shoreDraw;
        Vkm::OpenGL::Shader                     m_shoreDrawSkinned;
        Vkm::OpenGL::ComputeShader              m_shoreWater;
        Vkm::OpenGL::ComputeShader              m_shoreRows;
        Vkm::OpenGL::ComputeShader              m_shoreColumns;
        Vkm::OpenGL::FrameBuffer                m_underTarget{"water.underTarget"};
        Vkm::OpenGL::FrameBuffer                m_overTarget{"water.overTarget"};
        GLInstanceBatcher                       m_shoreBatcher;
        std::vector<uint32_t>                   m_shoreObjects;  ///< What lies over the square, this frame.
        std::unique_ptr<Vkm::OpenGL::Texture> m_height;        ///< R16F: the water's height above rest, on a coarse grid.
        std::unique_ptr<Vkm::OpenGL::Texture> m_under;         ///< R16F: meters under the water, 0 inside.
        std::unique_ptr<Vkm::OpenGL::Texture> m_underDepth;    ///< Its depth, keeping the topmost.
        std::unique_ptr<Vkm::OpenGL::Texture> m_over;          ///< R16F: 0 where the lowest over faces up.
        std::unique_ptr<Vkm::OpenGL::Texture> m_overDepth;     ///< Its depth, keeping the lowest.
        std::unique_ptr<Vkm::OpenGL::Texture> m_half;          ///< R32F: transformed along X, square meters.
        std::unique_ptr<Vkm::OpenGL::Texture> m_shore;         ///< R16F: meters to what breaks the water.
        glm::vec4                               m_shoreArea{0.0f};  ///< xy its corner on the XZ plane (least X, most Z), z its edge; w how far it looks round a point, 0 for none captured.
        float                                   m_shoreLevel = 0.0f;  ///< The level of the water this frame foams the waterlines of.
        float                                   m_capturesDue = 0.0f;  ///< Captures due since the last, by the seconds gone.
};

} // namespace Vkm::Engine
