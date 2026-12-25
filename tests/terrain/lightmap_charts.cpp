// Whose lightmap charts the levels of a terrain chunk read.

#include <cstdint>
#include <vector>

#include "core/frame/terrain_frame.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "system/terrain/terrain_system.h"

#include "harness/check.h"
#include "harness/fields.h"
#include "harness/game.h"
#include "harness/watch.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

TEST("a terrain chunk's coarser levels read the lightmap baked for its finest, and no other chunk's") {
    Game game;
    ResourceManager& resources = game.resources();

    // Two chunks a side, flat.
    const uint32_t side = 2 * TerrainChunks::CELLS + 1;
    TerrainAsset ground;
    ground.resolution = side;
    ground.size       = 20.0f;
    ground.heights.assign(static_cast<size_t>(side) * side, 0.0f);
    ground.weights.assign(static_cast<size_t>(side) * side * TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    const EntityId land = game.scene().createEntity();
    game.scene().add(land, Transform{});
    game.scene().add(land, Terrain{resources.add(std::move(ground), "test:ground"), true});

    TerrainWatch& seen = watchTerrains(game);
    std::vector<TerrainChunk> chunks;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        chunks = seen.frame().terrain->chunks;
        return seen.isSettled();
    });
    REQUIRE(ran > 0);
    REQUIRE(chunks.size() == 4u);

    bool finest = true;
    for (const TerrainChunk& chunk : chunks) {
        const MeshAsset& first = resources.get(chunk.levels[0]);
        for (const MeshHandle& level : chunk.levels) {
            finest = finest && resources.get(level).chartsOf == first.name();
        }
    }
    CHECK(finest);
    CHECK(resources.get(chunks[0].levels[1]).chartsOf != resources.get(chunks[1].levels[1]).chartsOf);
}
