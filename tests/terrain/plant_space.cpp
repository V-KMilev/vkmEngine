// The slots terrains' plants are listed in: runs given and taken back, and what each holds.

#include <algorithm>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

#include "core/frame/terrain_frame.h"
#include "system/terrain/terrain_plant_layers.h"
#include "system/terrain/terrain_plant_space.h"
#include "system/terrain/terrain_plants.h"

#include "harness/check.h"

using namespace Vkm::Engine;

namespace {

TerrainPlantLayers grass() {
    TerrainPlantLayers layers;
    layers.layers.resize(1);
    layers.layers[0].parts.resize(1);
    layers.layers[0].parts[0].bounds = {glm::vec3(0.0f), glm::vec3(1.0f)};
    return layers;
}

std::vector<TerrainPlants::Plant> row(uint32_t count, uint32_t from = 0) {
    std::vector<TerrainPlants::Plant> plants(count);
    for (uint32_t p = 0; p < count; ++p) plants[p].local[3].x = static_cast<float>(from + p);
    return plants;
}

} // namespace

TEST("whatever is listed, listed anew and freed, no two groups share a slot, each holds its own plants, and a run is kept while they fit it") {
    TerrainFrame frame;
    TerrainPlantSpace space(frame);
    const TerrainPlantLayers layers = grass();
    std::mt19937 dice(1);
    std::vector<uint32_t> groups(64, TerrainPlantSpace::NONE);
    std::vector<uint32_t> counts(groups.size(), 0);
    bool apart = true;
    bool own   = true;
    bool kept  = true;
    for (int step = 0; step < 2000; ++step) {
        const auto g = static_cast<size_t>(dice() % groups.size());
        // Few to many, as many as a page at the most, none now and then.
        const uint32_t count = dice() % 8 == 0 ? 0 : 1 + dice() % (1u << (dice() % 12 + 1));
        const uint32_t was   = groups[g] == TerrainPlantSpace::NONE ? 0 : frame.plantGroups[groups[g]].first;
        const uint32_t room  = groups[g] == TerrainPlantSpace::NONE ? 0 : frame.plantGroups[groups[g]].room;
        if (!space.list(groups[g], 0, layers, row(count, static_cast<uint32_t>(step)))) {
            while (space.wantsPage()) space.makePage();
            REQUIRE(space.list(groups[g], 0, layers, row(count, static_cast<uint32_t>(step))));
        }
        counts[g] = count;
        if (count > 0) {
            const TerrainPlantGroup& listed = frame.plantGroups[groups[g]];
            // Thinned to a quarter of it.
            if (room >= count && room <= 4 * count) kept = kept && listed.first == was;
            own = own && listed.count == count && frame.plants[listed.first].model[3].x == static_cast<float>(step)
                && frame.plants[listed.first + count - 1].model[3].x == static_cast<float>(static_cast<uint32_t>(step) + count - 1);
        }

        size_t draws = 0;
        std::vector<std::pair<uint32_t, uint32_t>> runs;
        for (size_t k = 0; k < groups.size(); ++k) {
            draws += counts[k];
            if (groups[k] == TerrainPlantSpace::NONE) continue;
            const TerrainPlantGroup& listed = frame.plantGroups[groups[k]];
            runs.emplace_back(listed.first, listed.first + listed.room);
            apart = apart && listed.count <= listed.room && listed.first % listed.room == 0;
        }
        std::sort(runs.begin(), runs.end());
        for (size_t r = 1; r < runs.size(); ++r) apart = apart && runs[r - 1].second <= runs[r].first;
        apart = apart && (runs.empty() || runs.back().second <= frame.plants.size()) && space.draws() == draws;
    }
    CHECK(apart);
    CHECK(own);
    CHECK(kept);
}
