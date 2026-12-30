#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/target/frame_buffer.h"
#include "vkm_opengl/texture/sampler.h"

namespace Vkm::OpenGL {
    class Texture;
}

namespace Vkm::Engine {

class GLSpentTextures;

constexpr uint32_t SHADOW_ATLAS_MIN_TILE_RES = 256;   ///< The smallest tile: still a shadow.
constexpr uint32_t SHADOW_CUBE_RES           = 1024;  ///< A point light's cube face's edge.
constexpr uint32_t MAX_SHADOW_CASTERS_2D     = 6;     ///< Casters in the 2D atlas (directional + spot).
constexpr uint32_t SHADOW_TILES_2D           = MAX_SHADOW_CASTERS_2D + 1;  ///< Tiles in the 2D atlas: one a caster, and the viewmodel's under the sun.
constexpr uint32_t MAX_SHADOW_CASTERS_CUBE   = 2;     ///< Point-light casters, one depth cube each.
constexpr uint32_t NUM_CASCADES              = 4;     ///< Sun shadow cascades, each taking one of the MAX_SHADOW_CASTERS_2D atlas tiles.

constexpr uint32_t OPEN_SKY_LAYER            = NUM_CASCADES;  ///< The layer after the cascades': what is fixed as the sky sees it from straight above, for the rain.

/// A rectangle of a sun layer, in texels.
struct SunLayerRect {
    uint32_t x      = 0;
    uint32_t y      = 0;
    uint32_t width  = 0;
    uint32_t height = 0;
};

/**
 * @brief Shadow depth: a tiled 2D atlas (moving things under the sun, and spots), a cube array (point lights) and the sun's layers (fixed things under the sun, a cascade each).
 *
 * The cubes, the sun's layers and the one more layer that the rain falls on (OPEN_SKY_LAYER) are made when first drawn into.
 *
 * A 2D caster's slot is a square power-of-two tile, laid out each frame; a point caster's slot is a layer of the cube array. A sun layer wraps: a texel belongs to a place in the light's fixed grid (GLSunLayerCache).
 */
class GLShadowAtlas {
    public:
        static constexpr uint32_t OPEN_SKY_RES   = 2048;  ///< The edge of OPEN_SKY_LAYER in texels.
        static constexpr float    OPEN_SKY_TEXEL = 0.1f;  ///< Of it, in meters: the edge of a roof is that sharp in the wet ground under it.

    public:
        GLShadowAtlas();
        ~GLShadowAtlas();

        GLShadowAtlas(const GLShadowAtlas& other) = delete;
        GLShadowAtlas& operator=(const GLShadowAtlas& other) = delete;

        GLShadowAtlas(GLShadowAtlas && other) = delete;
        GLShadowAtlas& operator=(GLShadowAtlas && other) = delete;

    public:
        /**
         * @brief Allocates the 2D atlas and its FBO; another resolution rebuilds it.
         *
         * What it allocates is cleared to the far plane, so an undrawn tile reads as lit.
         *
         * @param layerRes A sun layer's edge in texels: one of RenderSettings::SHADOW_RESOLUTIONS.
         */
        void init(uint32_t layerRes);

        /**
         * @brief Binds the 2D atlas FBO.
         *
         * Nothing is cleared: a tile is cleared when drawn.
         */
        void begin2D() const;

        /**
         * @brief Places this frame's 2D tiles, one per slot, largest first.
         *
         * Equal sizes give last frame's places, so a reused tile stays reused.
         *
         * @param sizes Per 2D slot, its tile's edge: a power of two from SHADOW_ATLAS_MIN_TILE_RES to tileResolution(); at most SHADOW_TILES_2D of them.
         * @return False when a size is out of range or they do not all fit; nothing is placed then.
         */
        bool layout(const std::vector<uint32_t>& sizes);

        /**
         * @brief Restricts draws to one 2D tile's viewport, clears it, and records @p signature for it, so a tile is reused only once something drew it.
         *
         * @param slot      The tile.
         * @param signature What the following draws put in it; 0 for a picture never kept.
         */
        void beginTile(uint32_t slot, uint64_t signature);

        /**
         * @brief Restricts draws to @p rect of sun layer @p layer and clears it; or clears only its stale places and restricts draws to the box around them, until the scissor test is turned off.
         *
         * @param layer The layer: its cascade.
         * @param rect  Where in the layer.
         * @param stale The places of it to clear; none for all of it.
         */
        void beginSunLayer(uint32_t layer, const SunLayerRect& rect, const std::vector<SunLayerRect>& stale);

        /**
         * @brief Copies OPEN_SKY_LAYER, for what moves to be drawn over the copy, which bind2D() binds from now on.
         *
         * @param signature What the following draws put in it.
         */
        void beginMovers(uint64_t signature);

        /// Restricts draws to @p rect of that copy.
        void drawMoversIn(const SunLayerRect& rect);

        /// Whether that copy already shows the movers that @p signature names, over the layer as it is.
        bool showsMovers(uint64_t signature) const { return m_moversSignature == signature; }

        /// Has bind2D() bind OPEN_SKY_LAYER itself: nothing moves over it.
        void withoutMovers() { m_moversSignature = 0; }

        /// Lets go of the sun's layers into @p spent, as a world comes up that has no use for them: the next beginSunLayer() makes them again.
        void releaseSunLayers(GLSpentTextures& spent);

        /// Lets go of OPEN_SKY_LAYER and of its copy into @p spent, as nothing asks what lies open to the sky.
        void releaseOpenSky(GLSpentTextures& spent);

        /**
         * @brief Where a sun layer sits in its texture's UV, as tileUV() of a tile.
         *
         * @param layer The layer: its cascade.
         * @return Its lowest corner in xy and its extent in zw.
         */
        static glm::vec4 sunLayerUV(uint32_t layer);

        /**
         * @brief Attaches face @p face of cube @p slot to the cube FBO, clears it, and records @p signature.
         *
         * @param slot      The point light's cube.
         * @param face      Its face, 0-5.
         * @param signature What the following draws put in it; 0 for a picture never kept.
         */
        void beginCubeFace(uint32_t slot, uint32_t face, uint64_t signature);

        /**
         * @brief Whether 2D tile @p slot already shows the picture @p signature names (ShadowCasterBatch::signature).
         *
         * Zero is never shown; a resize forgets every tile.
         *
         * @param slot      The 2D tile.
         * @param signature The picture the tile would be drawn as.
         * @return True when the tile can be reused; false when it must be drawn.
         */
        bool tileShows(uint32_t slot, uint64_t signature) const;

        /// The 2D tile @p slot's lower-left corner in the atlas, in texels; @p slot is one layout() placed.
        glm::vec2 tileCorner(uint32_t slot) const;

        /// The cube-face counterpart of tileShows, recorded by beginCubeFace().
        bool faceShows(uint32_t slot, uint32_t face, uint64_t signature) const;

        /**
         * @brief Forgets what every tile and face show, for a replaced world or a reloaded program: each can hash the same while drawing something else.
         */
        void invalidate();

        /**
         * @brief Binds the 2D atlas with a comparing sampler for sampler2DShadow, and beside it, on units of their own, the sun's layers and what lies open to the sky.
         *
         * @param unit Texture unit to bind the atlas and its comparison sampler to.
         */
        void bind2D(uint32_t unit) const;

        /// Binds the 2D atlas for a plain sampler2D, without a sampler object: one left on the unit would read the decals' maps there without their mips.
        void bind2DRaw(uint32_t unit) const;

        /**
         * @brief Binds the point lights' cube array and a comparing sampler, for a samplerCubeArrayShadow.
         *
         * A light's slot is its layer.
         *
         * @param unit Texture unit to bind the array and its sampler to.
         */
        void bindCubes(uint32_t unit) const;

        /**
         * @brief Where a tile sits in atlas UV: atlasUV = xy + localUV * zw.
         *
         * @param slot The 2D tile, as layout() placed it.
         * @return Its lowest corner in xy and its extent in zw; zero for a slot given no tile this frame.
         */
        glm::vec4 tileUV(uint32_t slot) const;

        /**
         * @brief The largest tile's edge in texels, as init() built it to fit GL_MAX_TEXTURE_SIZE.
         *
         * @return The edge in texels; zero before the first init().
         */
        uint32_t tileResolution() const { return m_tileRes; }

        /// A sun layer's edge in texels.
        uint32_t sunLayerResolution() const { return sunLayerResolution(m_tileRes); }

        /// A sun layer's edge in texels beside a largest tile of @p tileRes: twice it.
        static constexpr uint32_t sunLayerResolution(uint32_t tileRes) { return 2 * tileRes; }

        /**
         * @brief A depth texture as every shadow map is: filtered linearly, so a compare returns the bilinear share of four texels that passed, and clamped at its border (clampToTile in shaders/opengl/include/shadows.glsl keeps a tile's taps in it).
         *
         * @param name   Its label.
         * @param width  Texels across.
         * @param height Texels up.
         * @return The texture, 24-bit depth, its contents undefined until drawn.
         */
        static std::unique_ptr<Vkm::OpenGL::Texture> depthMap(
            const char* name,
            uint32_t width,
            uint32_t height
        );

        /// How a shadow map is read through a sampler2DShadow: as depthMap() filters it, comparing.
        static Vkm::OpenGL::Sampling comparing();

    private:
        /// Where one 2D tile sits in the atlas, in texels; a size of 0 is no tile.
        struct TileRect {
            uint32_t x    = 0;
            uint32_t y    = 0;
            uint32_t size = 0;

            bool operator==(const TileRect& other) const {
                return x == other.x && y == other.y && size == other.size;
            }

            bool operator!=(const TileRect& other) const { return !(*this == other); }
        };

    private:
        /// Makes the point lights' cubes at their first face drawn: in every game, as the stand-ins draw one (GLStandIns).
        void makeCubes();

        /// Makes a map of heights as OPEN_SKY_LAYER is, unless it is there, with the @p target that draws into it.
        static void makeHeights(
            const char* name,
            std::unique_ptr<Vkm::OpenGL::Texture>& heights,
            Vkm::OpenGL::FrameBuffer& target
        );

        /// Makes the layers that beginSunLayer() is to draw into: the sun's, or OPEN_SKY_LAYER.
        void makeLayers(uint32_t layer);

        /// Restricts draws to a rectangle of the bound @p target and clears it to the far plane.
        static void clearRect(
            Vkm::OpenGL::FrameBuffer& target,
            uint32_t x,
            uint32_t y,
            uint32_t width,
            uint32_t height
        );

    private:
        uint32_t m_tileRes = 0;

        std::vector<TileRect> m_tiles;  ///< Per 2D slot, where layout() placed it.

        // layout()'s workspace, kept for its capacity.
        std::vector<uint32_t> m_order;   ///< The slots, largest tile first.
        std::vector<TileRect> m_spare;   ///< Squares not yet taken.
        std::vector<TileRect> m_placed;  ///< Per 2D slot, where this layout puts it.

        std::vector<uint64_t> m_tileSignature;  ///< Per 2D slot: what it shows, 0 = nothing worth reusing.
        std::vector<uint64_t> m_faceSignature;  ///< Per cube slot and face, slot * 6 + face.
        uint64_t              m_moversSignature = 0;  ///< What m_moversOver shows; 0 while it is not read.

        Vkm::OpenGL::FrameBuffer m_fbo2D{"shadow_atlas.fbo2D"};
        Vkm::OpenGL::FrameBuffer m_fboSunLayers{"shadow_atlas.fboSunLayers"};
        Vkm::OpenGL::FrameBuffer m_fboOpenSky{"shadow_atlas.fboOpenSky"};
        Vkm::OpenGL::FrameBuffer m_fboMovers{"shadow_atlas.fboMovers"};
        Vkm::OpenGL::FrameBuffer m_fboCube{"shadow_atlas.fboCube"};

        std::unique_ptr<Vkm::OpenGL::Texture> m_atlas2D;
        std::unique_ptr<Vkm::OpenGL::Texture> m_sunLayers;   ///< A layer per cascade, side by side; none until a sun first draws something fixed, nor after releaseSunLayers().
        std::unique_ptr<Vkm::OpenGL::Texture> m_openSky;     ///< OPEN_SKY_LAYER; none while nothing asks what lies open to the sky.
        std::unique_ptr<Vkm::OpenGL::Texture> m_moversOver;  ///< A copy of m_openSky with what moves drawn over it; none until something does.
        std::unique_ptr<Vkm::OpenGL::Texture> m_cubes;       ///< A layer per point caster.

        // A sampler, not the texture's compare mode, so one pass reads a shadow map while another reads depth.
        std::unique_ptr<Vkm::OpenGL::Sampler> m_cmpSampler;
};

} // namespace Vkm::Engine
