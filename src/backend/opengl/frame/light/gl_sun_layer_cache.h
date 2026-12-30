#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "base/math/aabb.h"
#include "frame/light/gl_shadow_block.h"
#include "storage/light/gl_shadow_atlas.h"

namespace Vkm::Engine {

class GLAssetMirror;
struct RenderObjects;

/// A rectangle of a sun layer to draw again, or the stale places in it.
struct SunLayerJob {
    glm::mat4    lightVP = glm::mat4(1.0f);  ///< The light's grid over `rect` alone, so what lies outside clips.
    SunLayerRect rect{};
    uint32_t     layer   = 0;                ///< Its cascade, or OPEN_SKY_LAYER.
    float        levelsAt = 0.0f;            ///< The distance its fixed casters' levels are picked at (RenderObjects::meshAt): where an image pixel spans one layer texel.
    bool         movers   = false;           ///< Draws what may move, and is neither posed nor swaying, over a copy of the layer (GLShadowAtlas::beginMovers()); else what is fixed into the layer itself.

    std::vector<SunLayerRect> stale;  ///< The places in `rect` to draw again, in rows from its foot up; none for all of it.

    /// Where world @p box lands in the layer, clipped to `rect`.
    SunLayerRect placeOf(const Math::AABB& box) const;

    /// Whether @p box, which lies over `rect`, lands on anything the job draws.
    bool draws(const Math::AABB& box) const;
};

/// The sun and the eye that GLSunLayerCache::fit() fits the layers to.
struct SunLayerFit {
    glm::vec3 dir  = glm::vec3(0.0f);  ///< The sun's direction, normalized.
    glm::vec3 eye  = glm::vec3(0.0f);
    uint32_t  edge = 0;                ///< A layer's edge in texels.

    std::array<float, NUM_CASCADES> halfWidths{};  ///< Half the width each cascade covers, in meters.
};

/**
 * @brief What is fixed under the sun (ObjectDraw::fixed), kept in one layer a cascade around the eye, and what of it a frame draws again (docs/render/lighting-inside.md, "Shadow atlas").
 *
 * One more layer is kept in the same way for the rain, as if a sun stood straight above (docs/weather/inside.md, "The rain and the snow").
 */
class GLSunLayerCache {
    public:
        GLSunLayerCache()  = default;
        ~GLSunLayerCache() = default;

        GLSunLayerCache(const GLSunLayerCache& other) = default;
        GLSunLayerCache& operator=(const GLSunLayerCache& other) = default;

        GLSunLayerCache(GLSunLayerCache && other) = default;
        GLSunLayerCache& operator=(GLSunLayerCache && other) = default;

    public:
        /**
         * @brief How much wider than its reach a cascade is: its layer's window keeps a step and the filter outside the reach, whichever way it last stepped.
         *
         * @param edge A layer's edge in texels.
         * @return The factor its reach is widened by.
         */
        static float widening(uint32_t edge);

        /// Forget what each layer shows, so each is drawn again: for a new world, program or edge.
        void invalidate();

        /// Forget what OPEN_SKY_LAYER alone shows.
        void forgetOpenSky();

        /// Drop the last frame's rectangles to draw, for a frame that may fit no layer.
        void beginFrame();

        /**
         * @brief Fit every cascade's layer to the sun and the eye, record what of each to draw again, and fill its entry in @p data.
         *
         * @param sun     The sun, the eye and the cascades' widths.
         * @param objects The frame's objects, with what changed among them.
         * @param mirror  The copies of what the fixed casters draw.
         * @param data    Takes each layer's entry and their count.
         */
        void fit(
            const SunLayerFit& sun,
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            ShadowUBOData& data
        );

        /**
         * @brief Fit the layer that the rain falls on: what casts a shadow as it is seen from straight above, around the eye.
         *
         * What may move is drawn over a copy of what is fixed.
         *
         * @param eye     Where the eye is.
         * @param objects The frame's objects, with what changed among them.
         * @param mirror  The copies of what the fixed casters draw.
         * @param data    Takes the layer's entry, unless nothing casts.
         */
        void fitOpenSky(
            const glm::vec3& eye,
            const RenderObjects& objects,
            const GLAssetMirror& mirror,
            ShadowUBOData& data
        );

        /// The rectangles of the layers to draw again this frame; valid until the next fit().
        const std::vector<SunLayerJob>& jobs() const { return m_jobs; }

    private:
        /// A rectangle of the light's grid, in its texels.
        struct GridRect {
            glm::ivec2 from = glm::ivec2(0);  ///< Its lower left.
            glm::ivec2 to   = glm::ivec2(0);  ///< One past its upper right; empty when not past `from`.
        };

        /**
         * @brief What one layer shows: which sun, and which part of the light's grid.
         */
        struct SunLayer {
            glm::vec3  dir       = glm::vec3(0.0f);  ///< The sun it was fitted to.
            float      texel     = 0.0f;
            float      nearDepth = 0.0f;             ///< Along the sun: where the layer's depth starts.
            float      farDepth  = 0.0f;             ///< And where it ends.
            glm::ivec2 window    = glm::ivec2(0);    ///< The grid's texel at its lower-left corner.
            bool       drawn     = false;            ///< Whether it shows anything to keep; one that does not is drawn whole.
            uint64_t   fits      = 0;                ///< GLSunLayerCache::m_follows at its last fit.

            /// The grid's texel at the corner of a window around @p eye, at @p step texels a move.
            glm::ivec2 windowAt(const glm::vec3& eye, uint32_t edge, uint32_t step) const;
        };

        /// What an object's shadow in the layers was drawn from; default for an object with none.
        struct Shown {
            uint64_t   drawn  = 0;                    ///< GLCasterLook::drawn of each of its levels, with where each starts.
            uint64_t   placed = 0;                    ///< Where it stood (signMatrix()).
            Math::AABB box    = Math::AABB::empty();  ///< Around the copies of its levels, in the world; the object's own box may be of a mesh not yet up.
        };

    private:
        /// Follow the fixed casters, once a frame, and say whether there are any: with none, all that is kept is forgotten.
        bool follow(const RenderObjects& objects, const GLAssetMirror& mirror);

        /**
         * @brief Follow the fixed casters from the last fit to this one: note where they came, went, moved or are drawn from other copies (m_stale).
         *
         * @param objects The frame's objects.
         * @param mirror  The copies of what they draw.
         */
        void followCasters(const RenderObjects& objects, const GLAssetMirror& mirror);

        /**
         * @brief Say what cascade @p cascade's layer draws again, and move its window to the eye.
         *
         * @param sun     The eye and the layer's edge.
         * @param cascade Which cascade's layer, counted from the eye out.
         * @param wanted  The layer as it would be drawn now; its window is worked out here.
         */
        void fitLayer(const SunLayerFit& sun, uint32_t cascade, const SunLayer& wanted);

        /**
         * @brief Record the jobs that draw cascade @p cascade's layer again where a change stands (m_stale), or all of it once the changes cover it.
         *
         * @param cascade Which cascade's layer, its window where the eye is.
         * @param edge    A layer's edge in texels.
         */
        void addStale(uint32_t cascade, uint32_t edge);

        /// The entry the shader reads cascade @p cascade's layer through, @p edge texels along its edge.
        Shadow2DGPU entryOf(uint32_t cascade, uint32_t edge) const;

        /**
         * @brief Record the jobs that draw a rectangle of the grid into a layer: one for each part of it that does not wrap, none for an empty one.
         *
         * @param cascade Which cascade's layer it draws into.
         * @param rect    The rectangle.
         * @param edge    A layer's edge in texels.
         * @param stale   The only places drawn again, in rows from the foot up; a part with none is left out. None for all of it.
         */
        void addRect(
            uint32_t cascade,
            const GridRect& rect,
            uint32_t edge,
            const std::vector<GridRect>& stale = {}
        );

    private:
        SunLayer m_layers[NUM_CASCADES + 1];  ///< Each cascade's, and OPEN_SKY_LAYER; shown while the eye stays inside its window.
        uint64_t m_follows  = 0;      ///< The frames that followed the casters. A layer that was not fitted in the last of them missed a change.
        bool     m_followed = false;  ///< Whether this frame did.
        uint32_t m_turn     = 0;      ///< The layer whose turn it is to catch up with the sun.

        // The fixed casters as the last fit saw them.
        std::optional<uint64_t> m_serial;                   ///< RenderObjects::serial of that fit; none before the first.
        uint64_t                m_castersRevision = 0;      ///< GLAssetMirror::castersRevision().
        bool                    m_windy           = false;  ///< Whether some fixed casters swayed (RenderObjects::swaying), which the layers then leave out.
        std::vector<Shown>      m_shown;                    ///< By object index.

        Math::AABB m_fixedBox = Math::AABB::empty();  ///< Around every fixed caster there was: the depth the layers span, so it only grows.

        std::vector<Math::AABB>  m_stale;  ///< What the casters that changed since the last fit covered then and cover now.
        std::vector<SunLayerJob> m_jobs;   ///< What this frame draws again.
};

} // namespace Vkm::Engine
