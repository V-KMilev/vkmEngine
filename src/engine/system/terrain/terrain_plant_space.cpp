#include "system/terrain/terrain_plant_space.h"

#include <algorithm>

#include "system/terrain/terrain_plant_layers.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t PAGE_LOG2 = PagedArray<TerrainPlantDraw>::PAGE_LOG2;

uint32_t sizeFor(uint32_t count) {
    uint32_t log = 0;
    while ((uint32_t{1} << log) < count) ++log;
    return log;
}

} // namespace

void TerrainPlantSpace::expect(size_t draws) {
    size_t slots = PAGE;
    while (slots < 2 * draws) slots *= 2;
    m_wanted = std::max(m_wanted, slots);
}

bool TerrainPlantSpace::list(
    uint32_t& group,
    uint32_t placement,
    const TerrainPlantLayers& layers,
    const std::vector<TerrainPlants::Plant>& plants
) {
    const uint32_t draws = layers.drawsOf(plants);
    if (draws == 0) {
        free(group);
        return true;
    }
    std::vector<TerrainPlantGroup>& groups = m_frame.plantGroups;
    const uint32_t room = group == NONE ? 0 : groups[group].room;
    if (room < draws || room > ROOM_SLACK * draws) {
        const uint32_t size = sizeFor(draws);
        uint32_t first = 0;
        if (!allocateRun(size, first)) return false;
        free(group);
        if (m_freeGroups.empty()) {
            m_freeGroups.push_back(static_cast<uint32_t>(groups.size()));
            groups.emplace_back();
        }
        group = m_freeGroups.back();
        m_freeGroups.pop_back();
        groups[group].first = first;
        groups[group].room  = uint32_t{1} << size;
    }
    TerrainPlantGroup& listed = groups[group];
    m_draws -= listed.count;
    layers.write(plants, listed, m_frame.plants);
    m_draws += listed.count;
    listed.placement = placement;
    listed.revision  = ++m_revision;
    return true;
}

void TerrainPlantSpace::free(uint32_t& group) {
    if (group == NONE) return;
    TerrainPlantGroup& freed = m_frame.plantGroups[group];
    freeRun(freed.first, sizeFor(freed.room));
    m_draws       -= freed.count;
    freed          = {};
    freed.revision = ++m_revision;
    m_freeGroups.push_back(group);
    group = NONE;
}

void TerrainPlantSpace::clear() {
    m_frame.plants = {};
    m_frame.plantGroups.clear();
    m_freeRuns.clear();
    m_freeGroups.clear();
    m_wanted = PAGE;
    m_draws  = 0;
}

bool TerrainPlantSpace::allocateRun(uint32_t size, uint32_t& first) {
    PagedArray<TerrainPlantDraw>& slots = m_frame.plants;
    for (;;) {
        for (uint32_t from = size; from < m_freeRuns.size(); ++from) {
            std::set<uint32_t>& free = m_freeRuns[from];
            if (free.empty()) continue;
            first = *free.begin();
            free.erase(free.begin());
            // Split down to its size, each upper half left free.
            for (uint32_t half = from; half-- > size;) m_freeRuns[half].insert(first + (uint32_t{1} << half));
            return true;
        }
        if (wantsPage()) return false;
        if (slots.size() == slots.capacity()) {
            m_wanted = slots.capacity() + PAGE;
            return false;
        }
        // A slot is written before it is read, so growing into pages made writes none.
        const auto grown = static_cast<uint32_t>(slots.size());
        slots.extend(slots.capacity());
        for (uint32_t page = grown; page < slots.size(); page += PAGE) freeRun(page, PAGE_LOG2);
    }
}

void TerrainPlantSpace::freeRun(uint32_t first, uint32_t size) {
    if (m_freeRuns.size() <= size) m_freeRuns.resize(size + 1);
    while (m_freeRuns[size].erase(first ^ (uint32_t{1} << size)) > 0) {
        first &= ~(uint32_t{1} << size);
        ++size;
        if (m_freeRuns.size() <= size) m_freeRuns.resize(size + 1);
    }
    m_freeRuns[size].insert(first);
}

} // namespace Vkm::Engine
