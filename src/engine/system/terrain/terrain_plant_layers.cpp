#include "system/terrain/terrain_plant_layers.h"

#include <algorithm>
#include <cmath>
#include <type_traits>

#include "base/fnv1a.h"
#include "core/frame/weather/wind.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr std::array<float, PLANT_LEVELS> PLANT_LEVEL_DIAGONALS = {10.0f, 30.0f};  ///< Where a plant takes each coarser level, in its box's diagonals from the eye.

template<typename T>
void mix(uint64_t& key, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>, "its bytes are hashed, so it may keep nothing on the heap");
    key = fnv1a64Bytes(&value, sizeof(value), key);
}

TerrainPlantLayers::Part partOf(
    const TerrainPlantPart& part,
    const MeshAsset& mesh,
    const ResourceManager& resources
) {
    TerrainPlantLayers::Part drawn;
    drawn.mesh     = part.mesh;
    drawn.material = part.material;
    drawn.local    = part.local;
    drawn.bounds   = mesh.bounds;
    if (const MaterialAsset* material = resources.tryGet(part.material)) drawn.sway = material->sway;
    size_t found = 0;
    for (size_t level = 0; level < std::min(mesh.levels.size(), PLANT_LEVELS); ++level) {
        const MeshAsset* coarser = resources.tryGet(mesh.levels[level]);
        if (!coarser || !std::isfinite(coarser->drawnFrom)) continue;
        drawn.levels[found]    = mesh.levels[level];
        drawn.diagonals[found] = PLANT_LEVEL_DIAGONALS[level];
        ++found;
    }
    return drawn;
}

} // namespace

TerrainPlantLayers TerrainPlantLayers::of(const TerrainAsset& terrain, const ResourceManager& resources) {
    TerrainPlantLayers made;
    made.key = terrain.foliage.size();
    for (size_t f = 0; f < terrain.foliage.size(); ++f) {
        const TerrainFoliage& foliage = terrain.foliage[f];
        Layer layer;
        layer.maxDistance = foliage.maxDistance;
        layer.castShadows = foliage.castShadows;
        layer.drawsAPaint = TerrainPlants::fullDraws(terrain, f) / TerrainPlants::FULL_SQUARE;
        made.key          = TerrainPlants::scatterKey(foliage, made.key);
        mix(made.key, layer.maxDistance);
        mix(made.key, layer.castShadows);
        mix(made.key, layer.drawsAPaint);
        for (const TerrainPlantPart& part : foliage.parts) {
            const MeshAsset* mesh = resources.tryGet(part.mesh);
            const bool draws = mesh && mesh->bounds.valid();
            mix(made.key, draws ? mesh->version() : 0);
            if (!draws) continue;
            const Part& drawn = layer.parts.emplace_back(partOf(part, *mesh, resources));
            mix(made.key, drawn.mesh);
            mix(made.key, drawn.material);
            mix(made.key, drawn.local);
            mix(made.key, drawn.sway);
            for (const MeshHandle& level : drawn.levels) {
                mix(made.key, level);
                mix(made.key, level ? resources.get(level).version() : 0);
            }
        }
        made.layers.push_back(std::move(layer));
    }
    return made;
}

uint32_t TerrainPlantLayers::drawsOf(const std::vector<TerrainPlants::Plant>& plants) const {
    size_t draws = 0;
    for (const TerrainPlants::Plant& plant : plants) draws += layers[plant.layer].parts.size();
    return static_cast<uint32_t>(draws);
}

void TerrainPlantLayers::write(
    const std::vector<TerrainPlants::Plant>& plants,
    TerrainPlantGroup& group,
    PagedArray<TerrainPlantDraw>& slots
) const {
    group.count            = 0;
    group.maxDistance      = 0.0f;
    group.leastMaxDistance = 0.0f;
    for (const TerrainPlants::Plant& plant : plants) {
        const Layer& layer = layers[plant.layer];
        for (const Part& part : layer.parts) {
            TerrainPlantDraw& draw = slots[group.first + group.count];
            draw.mesh        = part.mesh;
            draw.material    = part.material;
            draw.model       = plant.local * part.local;
            draw.bounds      = Math::transform(draw.model, part.bounds);
            draw.maxDistance = layer.maxDistance;
            draw.sway        = part.sway;
            draw.castShadows = layer.castShadows;
            draw.levels      = part.levels;
            const float diagonal = glm::distance(draw.bounds.min, draw.bounds.max);
            for (size_t level = 0; level < PLANT_LEVELS; ++level) draw.levelFrom[level] = diagonal * part.diagonals[level];
            draw.bounds = Wind::roomToSway(draw.bounds, draw.model, draw.sway);

            if (group.count == 0) {
                group.bounds           = draw.bounds;
                group.leastMaxDistance = draw.maxDistance;
            }
            group.bounds.expand(draw.bounds);
            group.maxDistance      = std::max(group.maxDistance, draw.maxDistance);
            group.leastMaxDistance = std::min(group.leastMaxDistance, draw.maxDistance);
            ++group.count;
        }
    }
}

} // namespace Vkm::Engine
