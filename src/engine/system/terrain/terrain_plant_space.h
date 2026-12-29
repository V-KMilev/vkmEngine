#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

#include "core/frame/terrain_frame.h"
#include "system/terrain/terrain_plants.h"

namespace Vkm::Engine {

struct TerrainPlantLayers;

/**
 * @brief The slots of TerrainFrame::plants, given out as runs, one for each TerrainFrame::plantGroups entry.
 *
 * Its pages are made ahead, one at a time (makePage), as many as its terrains' plants ask for (expect), and it takes their length at once, so the indices past the plants move once as a terrain arrives. It grows by a page once no run is free. A run is a power of two long at a multiple of it, so two free halves join again and the same calls give the same runs.
 */
class TerrainPlantSpace {
    public:
        static constexpr uint32_t NONE = UINT32_MAX;  ///< No group.

    public:
        /// The space of @p frame, which outlives it.
        explicit TerrainPlantSpace(TerrainFrame& frame) : m_frame(frame) {}
        ~TerrainPlantSpace() = default;

        TerrainPlantSpace(const TerrainPlantSpace& other) = delete;
        TerrainPlantSpace& operator=(const TerrainPlantSpace& other) = delete;

        TerrainPlantSpace(TerrainPlantSpace && other) = delete;
        TerrainPlantSpace& operator=(TerrainPlantSpace && other) = delete;

    public:
        /**
         * @brief Wants the pages that groups of @p draws draws together may take, as a run is under twice its draws when given.
         *
         * It doubles until they fit, so paint that goes on adding plants seldom moves the indices past them.
         */
        void expect(size_t draws);

        /// Whether a page is to be made: the first, one of those expected, or the one more a run asked.
        bool wantsPage() const { return m_frame.plants.capacity() < m_wanted; }

        /// Makes a page of PAGE slots.
        void makePage() { m_frame.plants.reserve(m_frame.plants.capacity() + 1); }

        /// Every listed group's draws.
        size_t draws() const { return m_draws; }

        /**
         * @brief Lists @p plants in @p group's run where they fit it, else in a new run of their size.
         *
         * @param[in,out] group The group their tile had, or NONE. NONE once they draw nothing.
         * @param placement     Their terrain's index into TerrainFrame::placements.
         * @param layers        What they are drawn as.
         * @param plants        Grown from @p layers' terrain.
         * @return False where no run is free: @p group is as it was, and a page more is wanted.
         */
        bool list(
            uint32_t& group,
            uint32_t placement,
            const TerrainPlantLayers& layers,
            const std::vector<TerrainPlants::Plant>& plants
        );

        /// Frees @p group, unless it is NONE, and its run.
        void free(uint32_t& group);

        /// Gives back every page and group.
        void clear();

    private:
        static constexpr size_t   PAGE       = PagedArray<TerrainPlantDraw>::PAGE;
        static constexpr uint32_t ROOM_SLACK = 4;  ///< A run is kept until it is over this many times its draws, a halving past the twice it is given, so a tile thinned and thickened again keeps its run.

    private:
        /**
         * @brief Takes a free run of 2^@p size slots into @p first, growing into made pages when none is free.
         *
         * False when that leaves none.
         */
        bool allocateRun(uint32_t size, uint32_t& first);

        /// Gives back the run of 2^@p size slots at @p first, joined with its other half while that is free.
        void freeRun(uint32_t first, uint32_t size);

    private:
        TerrainFrame&                   m_frame;
        std::vector<std::set<uint32_t>> m_freeRuns;         ///< By the log2 of their length, the first slots of the free runs.
        std::vector<uint32_t>           m_freeGroups;
        size_t                          m_wanted   = PAGE;  ///< The slots its pages are to hold.
        size_t                          m_draws    = 0;
        uint64_t                        m_revision = 0;     ///< The last TerrainPlantGroup::revision given. Never goes back, also after clear().
};

} // namespace Vkm::Engine
