#pragma once

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_opengl/buffer/buffer.h"
#include "vkm_opengl/buffer/stream_ring.h"

#include "base/math/aabb.h"
#include "system/render/data/decal_data.h"
#include "system/render/render_limits.h"

namespace Vkm::OpenGL {
class ShaderBase;
}

namespace Vkm::Engine {

class GLAssetMirror;
struct RenderView;

/**
 * @brief The view's decals as the box draw and the forward programs lay them (shaders/opengl/include/decals.glsl): their records and their materials, and for the surfaces the prepass skips, per cell of a grid over the decals in sight a bit for each decal whose box reaches it.
 *
 * GLDecalPass fills it each frame the decals are in sight.
 *
 * The records stay on the GPU between frames, and a frame copies up those its DecalSet says changed since the copy it last took.
 */
class GLDecalBins {
    public:
        static constexpr uint32_t WORD_BITS        = 32;                 ///< Decals a word of a cell's bits names, and words a summary word does.
        static constexpr uint32_t CELLS_A_DECAL    = 8;                  ///< The most cells a box no wider than one reaches: two along each axis.
        static constexpr uint64_t MOST_BLOCK_BYTES = uint64_t{1} << 27;  ///< The least MAX_SHADER_STORAGE_BLOCK_SIZE GL 4.5 promises.

        /// What of a decal material's maps the decal arrays hold: DECAL_MAP_* in the shader prelude.
        static constexpr uint32_t MAP_COLOR   = 1u;  ///< Its albedo map: color, alpha the shape.
        static constexpr uint32_t MAP_NORMAL  = 2u;  ///< Its normal map.
        static constexpr uint32_t MAP_SURFACE = 4u;  ///< Its roughness and metallic map.
        static constexpr uint32_t MAP_COMING  = 8u;  ///< Its material, or a map it reads, is not up yet: the decal waits until it lands whole.

        /// The words of decal bits a cell holds for @p capacity decals, a multiple of WORD_BITS.
        static constexpr uint32_t wordsFor(uint32_t capacity) { return capacity / WORD_BITS; }

        /// The summary words a cell holds: a bit for each of its words of decal bits.
        static constexpr uint32_t summariesFor(uint32_t capacity) { return (wordsFor(capacity) + WORD_BITS - 1) / WORD_BITS; }

        /// The bytes of a cell for @p capacity decals.
        static constexpr uint64_t cellBytes(uint32_t capacity) {
            return uint64_t{wordsFor(capacity) + summariesFor(capacity)} * sizeof(uint32_t);
        }

        /// The most cells for @p capacity decals: as many as decals no wider than a cell reach, so they grow with the decals and not with how far apart they lie, and no more than the least storage block holds.
        static constexpr uint32_t mostCells(uint32_t capacity) {
            const uint64_t marked = uint64_t{CELLS_A_DECAL} * capacity;
            const uint64_t held   = MOST_BLOCK_BYTES / cellBytes(capacity);
            return static_cast<uint32_t>(marked < held ? marked : held);
        }

        /// A grid over the decals in sight: its low corner, its cells' edge, and its cells along each axis.
        struct Grid {
            glm::vec3  low{0.0f};
            float      edge = 1.0f;
            glm::uvec3 cells{1u};
        };

        /**
         * @brief The grid over decals in @p bounds: cells as wide as the median decal, so that those no wider reach no more than two along each axis, coarser where more than mostCells(@p capacity) would cover the bounds.
         *
         * @param bounds   The world box around every decal's box that the grid holds.
         * @param size     The median of their boxes' widest world sides; above 0.
         * @param capacity The decals the cells are laid out for.
         * @return The grid.
         */
        static Grid gridFor(const Math::AABB& bounds, float size, uint32_t capacity);

        /// A decal material as the programs read it (DecalMaterial).
        struct Material {
            glm::vec4  albedo{1.0f};   ///< The albedo factor, and the opacity in w.
            glm::vec4  surface{1.0f};  ///< Roughness, metallic, occlusion and normal scale.
            glm::uvec4 maps{0u};       ///< x: its layer of the decal arrays; y: MAP_* bits.
        };

        static_assert(sizeof(Material) == 48, "Material must match the std430 DecalMaterial");

    public:
        GLDecalBins();
        ~GLDecalBins();

        GLDecalBins(const GLDecalBins& other) = delete;
        GLDecalBins& operator=(const GLDecalBins& other) = delete;

        GLDecalBins(GLDecalBins && other) = delete;
        GLDecalBins& operator=(GLDecalBins && other) = delete;

    public:
        /// Whether some of @p view's decals land on something, within bounds its frustum meets.
        static bool shown(const RenderView& view);

        /**
         * @brief Takes @p view's decals and their materials: the records as DecalSet says, so that what lies still is not copied again; the materials each time, as their maps come up.
         *
         * @param view   Its decals.
         * @param mirror The materials' copies and the decal arrays.
         * @param stream The frame's.
         * @return Whether the decals went up: false where the stream refused them.
         */
        bool update(const RenderView& view, const GLAssetMirror& mirror, Vkm::OpenGL::StreamRing& stream);

        /**
         * @brief Lays the cells over @p view's decals in sight, cleared, with room for those update() took.
         *
         * @param view   Its decals' bounds and size, which gridFor makes the grid from, and its camera, whose sight cuts the bounds.
         * @param stream The frame's; it takes the cells that more decals outgrow.
         */
        void clearCells(const RenderView& view, Vkm::OpenGL::StreamRing& stream);

        /**
         * @brief Frees the cells once the frames reading them end, through @p stream; the next clearCells makes them again.
         *
         * The records stay.
         */
        void release(Vkm::OpenGL::StreamRing& stream);

        /// The records drawn: the newest of those update() took, to Config::MAX_DECALS.
        uint32_t count() const { return m_count; }

        /// Sets on @p program the cells' layout, which the shader reads to find a cell's bits: u_decalWords, u_decalGrid and u_decalCells.
        void bindGrid(Vkm::OpenGL::ShaderBase& program) const;

        /// Binds the records, the materials and the cells to their storage binding points.
        void bind() const;

    private:
        /// Copies up @p set's records that changed since the copy last taken; false where the stream refused them.
        bool copyRecords(const DecalSet& set, Vkm::OpenGL::StreamRing& stream);

        /// What the programs read of material @p handle.
        static Material materialOf(const MaterialHandle& handle, const GLAssetMirror& mirror);

    private:
        Vkm::OpenGL::DeviceStream m_records{"decal_bins.records"};
        Vkm::OpenGL::DeviceStream m_materials{"decal_bins.materials"};
        Vkm::OpenGL::Buffer       m_cells;         ///< Written by the binning alone; room for mostCells(m_capacity).
        uint32_t                  m_capacity = 0;  ///< The decals the cells are laid out for: a power of two, its largest since they were made.
        uint32_t                  m_first    = 0;  ///< The first record drawn, bound as the programs' record 0.
        uint32_t                  m_count    = 0;
        uint64_t                  m_source   = 0;  ///< The DecalSet the records were copied from (DecalSet::source), 0 for none.
        uint64_t                  m_version  = 0;  ///< And its version then.
        Grid                      m_grid;
        std::vector<Material>     m_materialScratch;
};

static_assert(GLDecalBins::cellBytes(Config::MAX_DECALS) <= GLDecalBins::MOST_BLOCK_BYTES, "a cell for Config::MAX_DECALS fits the least storage block");

} // namespace Vkm::Engine
