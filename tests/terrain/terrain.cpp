// Terrain: the asset and its file, the brushes that shape it, regridding, finding it with a ray, and what of it is drawn.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "vkm_platform/threading/thread_pool.h"

#include "base/math/aabb.h"
#include "core/clock.h"
#include "core/frame/arrival/render_readiness.h"
#include "core/frame/arrival/scene_change.h"
#include "core/frame/terrain_frame.h"
#include "core/frame/visibility.h"
#include "core/frame_context.h"
#include "core/frame_work.h"
#include "core/system.h"
#include "ecs/component/audio/ground_sound.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "io/asset/terrain_file.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_backend.h"
#include "system/render/render_system.h"
#include "system/terrain/terrain_brush.h"
#include "system/terrain/terrain_plants.h"
#include "system/terrain/terrain_system.h"

#include "harness/bodies.h"
#include "harness/check.h"
#include "harness/fields.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/scratch.h"
#include "harness/watch.h"
#include "harness/workers.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

uint32_t sideFor(size_t draws, size_t least) {
    uint32_t side = 1;
    while (4 * least * side * side <= draws) side *= 2;
    return side;
}

size_t tileAsk(size_t tiles) {
    return std::min(TerrainSystem::MAX_TILE_DRAWS / 8, TerrainPlants::MAX_PLANT_DRAWS / tiles);
}

uint8_t share(const TerrainAsset& terrain, int i, int j, uint32_t layer) {
    return terrain.weights[vertex(terrain, i, j) * TerrainAsset::WEIGHTS_PER_VERTEX + layer];
}

int shares(const TerrainAsset& terrain, int i, int j) {
    int sum = 0;
    for (uint32_t layer = 0; layer < TerrainAsset::WEIGHTS_PER_VERTEX; ++layer) {
        sum += share(terrain, i, j, layer);
    }
    return sum;
}

int settle(Game& game, TerrainWatch& seen, int most = FRAMES_AT_MOST) {
    return game.runUntil(most, [&](int) { return seen.isSettled(); });
}

void settleWithNoTime(World& world, bool covered, const std::function<void(const TerrainFrame&)>& seen) {
    TerrainSystem terrains;
    const auto settled = [&] {
        world.clock.beginFrame();
        world.work.beginFrame(world.clock.frameBegan(), NO_TIME_REFRESH, covered);
        terrains.update(world);
        const TerrainFrame& made = *world.terrain;
        seen(made);
        return made.owed == 0 && made.working == 0;
    };
    WAIT_FOR(settled());
}

std::vector<uint64_t> revisionsOf(const TerrainFrame& frame) {
    std::vector<uint64_t> revisions;
    for (const TerrainPlantGroup& group : frame.plantGroups) revisions.push_back(group.revision);
    return revisions;
}

// A terrain a vertex a meter, of layer 0 but the vertex at its middle, of layer 2, and the next along X, of layer 3.
TerrainAsset paintedAround() {
    TerrainAsset terrain = flat(33, 32.0f);
    const auto paint = [&](int i, int j, uint32_t layer) {
        uint8_t* shares = &terrain.weights[vertex(terrain, i, j) * TerrainAsset::WEIGHTS_PER_VERTEX];
        std::fill(shares, shares + TerrainAsset::WEIGHTS_PER_VERTEX, uint8_t{0});
        shares[layer] = 255;
    };
    paint(16, 16, 2);
    paint(17, 16, 3);
    return terrain;
}

TerrainHandle oneChunk(Game& game, Uploader*& uploader) {
    auto backend = std::make_unique<Uploader>();
    uploader = backend.get();
    game.systems().render.setBackend(std::move(backend), game.engine().window());
    const EntityId eye = game.scene().createEntity();
    game.scene().add(eye, Transform{});
    game.scene().add(eye, Camera{});
    const TerrainHandle handle = game.resources().add(flat(TerrainChunks::CELLS + 1, 40.0f), "test:wide");
    addGround(game.scene(), handle);
    return handle;
}

} // namespace

TEST("each brush raises, lowers, smooths, flattens, paints and plants under its dab, fading to its rim") {
    // 1 m between vertices; vertex (32, 32) is the middle.
    TerrainAsset terrain = flat(65, 64.0f);
    const TerrainBrush::Dab middle = dabAt({0.0f, 0.0f}, 8.0f);

    const GridRegion raised = TerrainBrush::raise(terrain, middle, 2.0f);
    CHECK(!raised.empty());
    CHECK(raised.i0 >= 24);
    CHECK(raised.i1 <= 40);
    CHECK_NEAR(terrain.heightAt(0.0f, 0.0f), 2.0f, 1e-5f);
    CHECK(terrain.heightAt(6.0f, 0.0f) > 0.0f);
    CHECK(terrain.heightAt(6.0f, 0.0f) < 2.0f);
    CHECK(terrain.heightAt(9.0f, 0.0f) == 0.0f);
    TerrainBrush::raise(terrain, middle, -0.5f);
    CHECK_NEAR(terrain.heightAt(0.0f, 0.0f), 1.5f, 1e-5f);

    // A spike, smoothed toward its neighbors.
    TerrainBrush::raise(terrain, dabAt({20.0f, 20.0f}, 0.5f, 1.0f), 3.0f);
    const float spike = terrain.heightAt(20.0f, 20.0f);
    CHECK(spike == 3.0f);
    TerrainBrush::smooth(terrain, dabAt({20.0f, 20.0f}, 3.0f, 1.0f));
    // Each height goes to the mean of the nine round it: the spike's ninth, its neighbors' too.
    CHECK_NEAR(terrain.heightAt(20.0f, 20.0f), spike / 9.0f, 1e-5f);
    CHECK_NEAR(terrain.heightAt(21.0f, 20.0f), spike / 9.0f, 1e-5f);

    TerrainBrush::flatten(terrain, dabAt({-20.0f, -20.0f}, 6.0f), 3.0f);
    CHECK_NEAR(terrain.heightAt(-20.0f, -20.0f), 3.0f, 1e-5f);
    CHECK(terrain.heightAt(-20.0f, -10.0f) == 0.0f);

    TerrainBrush::paint(terrain, middle, 2);
    CHECK(share(terrain, 32, 32, 2) == 255);
    CHECK(share(terrain, 32, 32, 0) == 0);
    CHECK(share(terrain, 37, 32, 2) > 0);
    CHECK(share(terrain, 37, 32, 0) > 0);
    CHECK(share(terrain, 50, 32, 0) == 255);
    for (int i = 20; i <= 44; ++i) CHECK(shares(terrain, i, 32) == 255);

    terrain.foliage.emplace_back();
    TerrainBrush::grow(terrain, middle, 0, 1.0f);
    REQUIRE(terrain.foliage[0].density.size() == terrain.heights.size());
    CHECK(terrain.foliage[0].density[vertex(terrain, 32, 32)] == 255);
    CHECK(terrain.foliage[0].density[vertex(terrain, 50, 32)] == 0);
    TerrainBrush::grow(terrain, dabAt({0.0f, 0.0f}, 2.0f, 1.0f), 0, 0.0f);
    CHECK(terrain.foliage[0].density[vertex(terrain, 32, 32)] == 0);

    // A dab off the grid touches nothing.
    CHECK(TerrainBrush::raise(terrain, dabAt({200.0f, 0.0f}, 8.0f), 1.0f).empty());
}

TEST("resample regrids a terrain over the same ground, keeping its shape, its paint and its plants") {
    TerrainAsset terrain = flat(33, 32.0f);
    // A slope along X, the east half painted with layer 1 and planted.
    terrain.foliage.emplace_back();
    terrain.foliage[0].density.assign(33 * 33, 0);
    for (int j = 0; j < 33; ++j) {
        for (int i = 0; i < 33; ++i) {
            terrain.heights[vertex(terrain, i, j)] = 0.25f * static_cast<float>(i);
            if (i < 16) continue;
            terrain.weights[vertex(terrain, i, j) * 4]     = 0;
            terrain.weights[vertex(terrain, i, j) * 4 + 1] = 255;
            terrain.foliage[0].density[vertex(terrain, i, j)] = 255;
        }
    }
    TerrainAsset finer = terrain;

    REQUIRE(finer.resample(65));
    CHECK(finer.resolution == 65);
    CHECK(finer.size == 32.0f);
    CHECK(finer.hasValidGrid());
    for (const float x : {-15.0f, -7.3f, 0.2f, 9.9f, 15.5f}) {
        CHECK_NEAR(finer.heightAt(x, 3.1f), terrain.heightAt(x, 3.1f), 1e-4f);
    }
    CHECK(share(finer, 50, 10, 1) == 255);
    CHECK(share(finer, 10, 10, 0) == 255);
    CHECK(finer.foliage[0].density[vertex(finer, 50, 10)] == 255);
    CHECK(finer.foliage[0].density[vertex(finer, 10, 10)] == 0);
    for (int i = 0; i < 65; ++i) CHECK(shares(finer, i, 30) == 255);

    // Back to the coarse grid: every vertex it still has is the one it had.
    REQUIRE(finer.resample(33));
    CHECK(finer.heights == terrain.heights);

    // No grid of that side: refused, nothing changed.
    for (const uint32_t side : {40u, 17u, 2049u}) CHECK(!finer.resample(side));
    CHECK(finer.resolution == 33);
    CHECK(finer.heights == terrain.heights);
}

TEST("level ground is lit as level up to the edge of a ditch and on its bottom, along each axis alone, and a slope as steep as between its sides") {
    const auto normalOf = [](float alongX, float alongZ) { return glm::normalize(glm::vec3(-alongX, 1.0f, -alongZ)); };
    // A vertex a meter: the ground climbs along the ditch, whose edge and bottom are level across it.
    for (const bool across : {false, true}) {
        TerrainAsset terrain = flat(9, 8.0f);
        for (int far = 0; far < 9; ++far) {
            for (int along = 0; along < 9; ++along) {
                const float height = 0.5f * static_cast<float>(along) - (far > 3 ? 2.0f : 0.0f);
                terrain.heights[across ? vertex(terrain, along, far) : vertex(terrain, far, along)] = height;
            }
        }
        const glm::vec3 level = across ? normalOf(0.5f, 0.0f) : normalOf(0.0f, 0.5f);
        for (const int far : {0, 2, 3, 4, 8}) {
            CHECK_NEAR(across ? terrain.normalAt(5, far) : terrain.normalAt(far, 5), level, 1e-6f);
        }
    }

    TerrainAsset hill = flat(9, 8.0f);
    for (int j = 0; j < 9; ++j) {
        for (int i = 0; i < 9; ++i) hill.heights[vertex(hill, i, j)] = 0.1f * static_cast<float>(i * i);
    }
    CHECK_NEAR(hill.normalAt(4, 4), normalOf(0.8f, 0.0f), 1e-6f);
    // At the grid's edge there is one neighbor.
    CHECK_NEAR(hill.normalAt(8, 4), normalOf(1.5f, 0.0f), 1e-6f);
    CHECK_NEAR(hill.normalAt(0, 4), normalOf(0.1f, 0.0f), 1e-6f);
}

TEST("the ground at a point of the world gives the layer that is strongest there, and its sound") {
    const TerrainAsset painted = paintedAround();
    CHECK(painted.strongestLayerAt(0.4f, 0.0f) == 2u);
    CHECK(painted.strongestLayerAt(0.6f, 0.0f) == 3u);
    CHECK(painted.strongestLayerAt(0.5f, 0.0f) == 2u);
    // A fifth of each painted vertex is left at 0.5 m along X and 0.6 m along Z, and the rest is the ground's.
    CHECK(painted.strongestLayerAt(0.5f, 0.6f) == 0u);
    CHECK(painted.strongestLayerAt(-1e3f, 0.0f) == 0u);
    CHECK(painted.strongestLayerAt(1e3f, 1e3f) == 0u);
    TerrainAsset faulty = painted;
    faulty.weights.pop_back();
    CHECK(!faulty.strongestLayerAt(0.0f, 0.0f));
    TerrainAsset sizeless = painted;
    sizeless.size = 0.0f;
    CHECK(!sizeless.strongestLayerAt(0.0f, 0.0f));

    World world;
    Scene& scene = world.scene;
    Transform placed;
    placed.position = {10.0f, 2.0f, 0.0f};
    placed.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const EntityId ground = scene.createEntity();
    scene.add(ground, placed);
    Terrain terrain{world.resources.add(TerrainAsset(painted), "test:painted")};
    terrain.groundSounds.resize(3);
    scene.add(ground, terrain);
    const EntityId bare = scene.createEntity();
    scene.add(bare, placed);

    // The vertex at 1 m along the terrain's X is 1 m along the world's -Z of its entity, turned a quarter about up.
    const glm::vec3 middle(10.0f, 2.0f, 0.0f);
    const glm::vec3 beside(10.0f, 2.0f, -1.0f);
    const glm::vec3 aside(11.0f, 2.0f, 0.0f);
    const auto layerAt = [&](EntityId id, const glm::vec3& at) { return terrainLayerAt(scene, world.resources, id, at); };
    CHECK(layerAt(ground, middle) == 2u);
    CHECK(layerAt(ground, beside) == 3u);
    CHECK(layerAt(ground, {10.0f, -40.0f, -1.0f}) == 3u);
    CHECK(layerAt(ground, aside) == 0u);
    CHECK(!layerAt(bare, middle));
    CHECK(!layerAt(EntityId{}, middle));

    // The terrain names no sound for layer 3, so the entity's own is heard there.
    const Terrain& held = scene.get<Terrain>(ground);
    const auto soundAt = [&](EntityId id, const glm::vec3& at) { return groundSoundAt(scene, world.resources, id, at); };
    CHECK(soundAt(ground, middle) == &held.groundSounds[2]);
    CHECK(soundAt(ground, aside) == &held.groundSounds[0]);
    CHECK(soundAt(ground, beside) == nullptr);
    scene.add(ground, GroundSound{});
    CHECK(soundAt(ground, beside) == scene.tryGet<GroundSound>(ground));
    CHECK(soundAt(ground, middle) == &held.groundSounds[2]);
    CHECK(soundAt(EntityId{}, middle) == nullptr);
}

TEST("TerrainBrush::hit finds where a ray meets the surface, and misses what it does not reach") {
    TerrainAsset terrain = flat(65, 64.0f);
    TerrainBrush::raise(terrain, dabAt({0.0f, 0.0f}, 12.0f), 4.0f);

    float t = 0.0f;
    const glm::vec3 above(5.0f, 50.0f, 5.0f);
    REQUIRE(TerrainBrush::hit(terrain, above, {0.0f, -1.0f, 0.0f}, 100.0f, t));
    CHECK_NEAR(t, 50.0f - terrain.heightAt(5.0f, 5.0f), 0.01f);

    // Low across the hill from its foot: it strikes the near slope, not the far one.
    const glm::vec3 from(-30.0f, 2.0f, 0.0f);
    const glm::vec3 across = glm::normalize(glm::vec3(1.0f, 0.02f, 0.0f));
    REQUIRE(TerrainBrush::hit(terrain, from, across, 100.0f, t));
    const glm::vec3 struck = from + across * t;
    CHECK(struck.x < 0.0f);
    CHECK_NEAR(struck.y, terrain.heightAt(struck.x, struck.z), 0.02f);

    CHECK(!TerrainBrush::hit(terrain, above, {0.0f, 1.0f, 0.0f}, 100.0f, t));
    CHECK(!TerrainBrush::hit(terrain, above, {0.0f, -1.0f, 0.0f}, 20.0f, t));
    CHECK(!TerrainBrush::hit(terrain, {100.0f, 50.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, 100.0f, t));

    // A 0.4 m terrain at its finest grid aimed at from 4.5 km: half a square is under a float's step of the distance, and the march still ends on it.
    const TerrainAsset tiny = flat(TerrainAsset::MAX_RESOLUTION, 0.4f);
    const glm::vec3 far(-4500.0f, 0.01f, 0.0f);
    const glm::vec3 toward = glm::normalize(-far);
    REQUIRE(TerrainBrush::hit(tiny, far, toward, 5000.0f, t));
    CHECK_NEAR(far + toward * t, glm::vec3(0.0f), 0.2f);

    // However far it may look: up from the editor view's steepest pitch, where its forward leans 6e-8 off upright, and down from a thousand kilometers up.
    const float unbounded = std::numeric_limits<float>::infinity();
    const TerrainAsset wide = flat(TerrainAsset::MAX_RESOLUTION, 1024.0f);
    const glm::vec3 up = glm::normalize(glm::vec3(0.0f, 1.0f, -6e-8f));
    CHECK(!TerrainBrush::hit(wide, {10.0f, 2.0f, 10.0f}, up, unbounded, t));
    REQUIRE(TerrainBrush::hit(wide, {10.0f, 1e6f, 10.0f}, -up, unbounded, t));
    CHECK_NEAR(t, 1e6f, 0.1f);
}

TEST("a terrain whose grid is not whole is refused alike by its brushes, its regrid, its drawing and its collider, and one of more plant layers than a terrain may have by the last two, each said once") {
    TerrainAsset broken = flat(33, 32.0f);
    broken.weights.pop_back();
    broken.foliage.emplace_back();
    CHECK(!broken.hasValidGrid());
    const std::vector<float> heights = broken.heights;
    CHECK(TerrainBrush::raise(broken, dabAt({0.0f, 0.0f}, 8.0f), 1.0f).empty());
    CHECK(TerrainBrush::paint(broken, dabAt({0.0f, 0.0f}, 8.0f), 1).empty());
    CHECK(TerrainBrush::grow(broken, dabAt({0.0f, 0.0f}, 8.0f), 0, 1.0f).empty());
    CHECK(broken.heights == heights);
    CHECK(!broken.resample(65));
    TerrainAsset uneven = flat(33, 32.0f);
    uneven.resolution = 34;
    CHECK(TerrainBrush::raise(uneven, dabAt({0.0f, 0.0f}, 8.0f), 1.0f).empty());

    // Its file cannot be read back.
    ResourceManager resources;
    const std::vector<uint8_t> written = TerrainFile::encode(broken, resources);
    CHECK(!TerrainFile::decode(written.data(), written.size()).error.empty());

    // In a world: a sound terrain is drawn and stood on; the broken one and the one layered too deep are neither, and nothing is made for their plants.
    Game game;
    Scene& scene = game.scene();
    ResourceManager& assets = game.resources();
    TerrainAsset deep = flat(33, 32.0f);
    deep.foliage.resize(TerrainAsset::MAX_FOLIAGE + 1);
    const TerrainHandle layered = assets.add(std::move(deep), "test:deep");
    const EntityId good = addGround(scene, assets.add(flat(33, 32.0f), "test:good"));
    const EntityId bad  = addGround(scene, assets.add(std::move(broken), "test:broken"));
    const EntityId over = addGround(scene, layered);
    scene.get<Transform>(bad).position  = {100.0f, 0.0f, 0.0f};
    scene.get<Transform>(over).position = {200.0f, 0.0f, 0.0f};
    const EntityId onGood = addCrate(scene, {0.0f, 2.0f, 0.0f});
    const EntityId onBad  = addCrate(scene, {100.0f, 2.0f, 0.0f});
    const EntityId onOver = addCrate(scene, {200.0f, 2.0f, 0.0f});
    Watch& seen = watch(game);
    const auto drawn = [&] {
        std::vector<EntityId> entities;
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) entities.push_back(chunk.entity);
        return entities;
    };
    // Changed while it is refused still; then, a layer taken away, it is a terrain again.
    const int refused = 60;
    bool layerless    = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int frame) {
        if (frame == 2) assets.commit(layered);
        if (layerless) return drawn().size() == 2;
        if (frame < refused || drawn().empty()) return false;
        CHECK(drawn() == std::vector<EntityId>({good}));
        CHECK(seen.frame().terrain->plants.capacity() == 0u);
        CHECK_NEAR(scene.get<Transform>(onGood).position.y, 0.5f, 0.02f);
        CHECK(scene.get<Transform>(onBad).position.y < -1.0f);
        CHECK(scene.get<Transform>(onOver).position.y < -1.0f);
        assets.edit(layered).foliage.pop_back();
        assets.commit(layered);
        layerless = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(drawn() == std::vector<EntityId>({good, over}));
    CHECK(countInLog("cannot be drawn") == 2);
    CHECK(countInLog("cannot be collided with") == 2);
}

TEST("a terrain grows its plants on its surface where their density is painted, as many as it asks, the same every time") {
    // 1 m squares; the east half painted full at two plants a square meter, on a hill.
    auto grow = [](std::vector<glm::mat4>& out) {
        Game game;
        TerrainAsset terrain = grassland(game.resources(), 65, 2.0f, 0);
        TerrainBrush::raise(terrain, dabAt({10.0f, 0.0f}, 12.0f), 3.0f);
        TerrainFoliage& grass = terrain.foliage[0];
        for (int j = 0; j < 65; ++j) {
            for (int i = 32; i < 65; ++i) grass.density[vertex(terrain, i, j)] = 255;
        }
        grass.minScale = 0.5f;
        grass.maxScale = 1.5f;
        grass.seed     = 3;
        const TerrainAsset kept = terrain;
        addGround(game.scene(), game.resources().add(std::move(terrain), "test:meadow"));
        TerrainWatch& seen = watchTerrains(game);
        REQUIRE(settle(game, seen) > 0);
        for (const TerrainPlantDraw& plant : listedPlants(*seen.frame().terrain)) out.push_back(plant.model);
        return kept;
    };
    std::vector<glm::mat4> first, second;
    const TerrainAsset terrain = grow(first);
    grow(second);

    // 32 columns of 64 squares painted at every corner hold two each; the column beside them, half painted, one.
    CHECK(first.size() == 32u * 64u * 2u + 64u);
    bool painted = true, onGround = true, sized = true;
    for (const glm::mat4& model : first) {
        const glm::vec3 at(model[3]);
        const float size = glm::length(glm::vec3(model[0]));
        painted  = painted && at.x >= -1.0f;
        onGround = onGround && std::fabs(at.y - terrain.heightAt(at.x, at.z)) < 1e-4f;
        sized    = sized && size >= 0.5f - 1e-4f && size <= 1.5f + 1e-4f;
    }
    CHECK(painted);
    CHECK(onGround);
    CHECK(sized);
    CHECK(first == second);
}

TEST("plants grow as thick as asked, up to the most that all the terrains share and the most of one tile, and the log says when they are thinned") {
    // Flat terrains alike, a layer painted full over each or within two tiles of it alone: the plants that each lists once they owe nothing.
    auto grown = [](uint32_t vertices, float size, float perSquareMeter, bool twoTiles = false, size_t terrains = 1) {
        Game game;
        for (size_t t = 0; t < terrains; ++t) {
            TerrainAsset terrain = grassland(game.resources(), vertices, perSquareMeter, twoTiles ? 0 : 255);
            terrain.size = size;
            if (twoTiles) {
                paintTile(terrain, 0, 0, 255);
                paintTile(terrain, 2, 0, 255);
            }
            addGround(game.scene(), game.resources().add(std::move(terrain), "test:meadow" + std::to_string(t)));
        }
        TerrainWatch& seen = watchTerrains(game);
        bool underTwice    = true;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
            underTwice = underTwice && listedCount(*seen.frame().terrain) <= 2 * TerrainPlants::MAX_PLANT_DRAWS;
            return seen.isSettled();
        });
        REQUIRE(ran > 0);
        CHECK(underTwice);
        std::vector<size_t> each(terrains, 0);
        for (const TerrainPlantGroup& group : seen.frame().terrain->plantGroups) {
            if (group.count > 0) each[group.placement] += group.count;
        }
        return each;
    };
    using Counts = std::vector<size_t>;
    const size_t budget  = TerrainPlants::MAX_PLANT_DRAWS;
    const size_t tile    = TerrainSystem::MAX_TILE_DRAWS;
    const size_t squares = TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE;

    // 2 m squares asking a whole number each, two at the least: half the budget, then a quarter, no tile past its own.
    const uint32_t few = sideFor(budget / 2, 2);
    const size_t half  = budget / 2 / (few * few);
    REQUIRE(half * squares <= tile);
    CHECK(grown(few + 1, 2.0f * few, static_cast<float>(half) / 4.0f) == Counts{budget / 2});
    CHECK(grown(few + 1, 2.0f * few, static_cast<float>(half) / 8.0f) == Counts{budget / 4});
    CHECK(countInLog("draws every terrain's plants make together") == 0);

    // Twice the budget: each square grows half its ask, the budget whole.
    const uint32_t many = sideFor(2 * budget, 2);
    const size_t twice  = 2 * budget / (many * many);
    REQUIRE(twice * squares / 2 <= tile);
    CHECK(grown(many + 1, 2.0f * many, static_cast<float>(twice) / 4.0f) == Counts{budget});
    CHECK(countInLog("draws every terrain's plants make together") == 1);

    // 1 m squares, two tiles painted within themselves, their 7 x 7 squares' worth, each asking twice its own: each grows its own, give or take a plant a square, under the budget.
    REQUIRE(4 * tile <= budget);
    const size_t two = grown(33, 32.0f, static_cast<float>(2 * tile) / 49.0f, true).front();
    CHECK(two + 2 * squares >= 2 * tile);
    CHECK(two <= 2 * (tile + squares));
    CHECK(countInLog("such a tile grows that many") == 1);

    // Terrains that together ask twice the budget: each grows half its ask.
    const uint32_t across = 2 * TerrainChunks::CELLS;
    const size_t tiles    = across * across / squares;
    const size_t terrains = 2 * budget / (tiles * tileAsk(tiles));
    const float thick     = static_cast<float>(tileAsk(tiles) / squares);
    CHECK(grown(across + 1, static_cast<float>(across), thick, false, terrains) == Counts(terrains, budget / terrains));
}

TEST("a plant layer given parts or plants a square asks again what its paint does: past MAX_PLANT_DRAWS every square thinned to it, past MAX_TILE_DRAWS a tile's, and back") {
    using Edit = std::function<void(TerrainFoliage&)>;
    // The plants listed the frame each edit's are all grown and listed again, quiet: before the first, and after each.
    auto listedAfter = [](Game& game, TerrainWatch& seen, TerrainHandle meadow, const std::vector<Edit>& edits) {
        std::vector<size_t> listed;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
            if (!seen.isSettled()) return false;
            listed.push_back(listedCount(*seen.frame().terrain));
            if (listed.size() > edits.size()) return true;
            edits[listed.size() - 1](game.resources().edit(meadow).foliage[0]);
            game.resources().commit(meadow);
            return false;
        });
        REQUIRE(ran > 0);
        return listed;
    };
    const Edit addPart = [](TerrainFoliage& layer) { layer.parts.push_back(layer.parts.front()); };
    const size_t budget = TerrainPlants::MAX_PLANT_DRAWS;

    {
        // 2 m squares, each asking a whole number of plants of one part, two at the least: the budget whole.
        Game game;
        const uint32_t side  = sideFor(budget, 2);
        const auto plants    = static_cast<float>(budget / (side * side));
        TerrainAsset terrain = grassland(game.resources(), side + 1, plants / 4.0f, 255);
        terrain.size = 2.0f * side;
        const TerrainHandle meadow = game.resources().add(std::move(terrain), "test:meadow");
        addGround(game.scene(), meadow);
        addEye(game.scene());
        TerrainWatch& seen = watchTerrains(game);
        // A part more asks twice the draws: each square grows half its plants, two parts each; then the one part left, as many again; twice the plants a square, half of them; a quarter, every square's whole ask.
        const std::vector<size_t> listed = listedAfter(game, seen, meadow, {
            addPart,
            [](TerrainFoliage& layer) { layer.parts.pop_back(); },
            [](TerrainFoliage& layer) { layer.perSquareMeter *= 2.0f; },
            [](TerrainFoliage& layer) { layer.perSquareMeter /= 4.0f; },
        });
        CHECK(listed == std::vector<size_t>{budget, budget, budget, budget, budget / 2});
    }
    {
        // 1 m squares, one tile painted within itself, its 7 x 7 squares asking half its own of one part: three parts more ask twice it, and it grows its own, give or take a plant a square.
        Game game;
        const size_t tile    = TerrainSystem::MAX_TILE_DRAWS;
        const size_t squares = TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE;
        TerrainAsset terrain = grassland(game.resources(), 33, static_cast<float>(tile) / 2.0f / 49.0f, 0);
        paintTile(terrain, 0, 0, 255);
        const TerrainHandle meadow = game.resources().add(std::move(terrain), "test:meadow");
        addGround(game.scene(), meadow);
        addEye(game.scene());
        TerrainWatch& seen = watchTerrains(game);
        const std::vector<size_t> listed = listedAfter(game, seen, meadow, {[&](TerrainFoliage& layer) {
            for (int k = 0; k < 3; ++k) addPart(layer);
        }});
        REQUIRE(listed.size() == 2u);
        CHECK(listed[0] + squares >= tile / 2);
        CHECK(listed[0] <= tile / 2 + squares);
        CHECK(listed[1] + 4 * squares >= tile);
        CHECK(listed[1] <= tile + 4 * squares);
    }
}

TEST("a terrain arriving is drawn once whole, owing till then what it has still to make and its showing, the renderer told what it owes, and whole, a stroke is drawn the frame it lands") {
    Game game;
    // Eight chunks a side, 2^8 + 1 vertices.
    const uint32_t side     = 8;
    const uint32_t vertices = side * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = game.resources().add(flat(vertices, 80.0f), "test:wide");
    addGround(game.scene(), handle);
    Watch& seen   = watch(game);
    uint32_t owed = side * side + 1;
    bool told     = true;
    bool struck   = false;
    float highest = 0.0f;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (struck) {
            for (const TerrainChunk& chunk : listed.chunks) highest = std::max(highest, chunk.bounds.max.y);
            return true;
        }
        // What it owes never grows, the renderer is told it, and none of it is drawn until all of it is made.
        told = told && listed.owed <= owed && seen.frame().readiness.making == listed.owed;
        told = told && (listed.chunks.empty() || listed.chunks.size() == side * side);
        owed = listed.owed;
        if (owed > 0) return false;
        TerrainAsset& edited = game.resources().edit(handle);
        game.resources().commit(handle, TerrainBrush::raise(edited, dabAt({0.0f, 0.0f}, 6.0f), 4.0f));
        struck = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(told);
    CHECK_NEAR(highest, 4.0f, 1e-3f);
}

TEST("a terrain made whole is drawn once the backend holds its meshes and its weight map, the frame after at the soonest, owing its showing till then, whatever else it owes") {
    Game game;
    Uploader* uploader = nullptr;
    oneChunk(game, uploader);
    Watch& seen = watch(game);
    // Made whole, the backend, which owes an upload of its own for good, takes nothing for three frames, then all.
    std::vector<uint32_t> owed;
    std::vector<size_t>   listed;
    bool hidden = true;  // None of it drawn before.
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& at = *seen.frame().terrain;
        if (owed.empty() && (at.working > 0 || at.owed != 1)) {
            hidden = hidden && at.chunks.empty() && at.owed > 0;
            return false;
        }
        owed.push_back(at.owed);
        listed.push_back(at.chunks.size());
        uploader->take(owed.size() >= 3, owed.size() >= 3);
        return owed.size() == 6;
    });
    REQUIRE(ran > 0);
    CHECK(hidden);
    CHECK(owed == std::vector<uint32_t>{1, 1, 1, 1, 0, 0});
    CHECK(listed == std::vector<size_t>{0, 0, 0, 0, 1, 1});
}

TEST("a terrain given another grid is drawn as it was until the new one shows, then only the new, and gone it leaves neither") {
    Game game;
    ResourceManager& resources = game.resources();
    const size_t meshes = resources.countOfType<MeshAsset>();
    // Two chunks a side, then eight: more than a frame makes.
    const TerrainHandle handle = resources.add(flat(2 * TerrainChunks::CELLS + 1, 40.0f), "test:wide");
    const EntityId ground = addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    const auto finest = [&] {
        std::vector<MeshHandle> levels;
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) levels.push_back(chunk.levels[0]);
        return levels;
    };
    std::vector<MeshHandle> old;
    std::vector<MeshHandle> shown;
    bool kept    = true;
    bool alive   = true;
    bool removed = true;
    bool painted = false;
    bool drawn   = false;
    bool left    = false;
    int  phase   = 0;
    int  waited  = 0;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (phase == 0) {
            if (!seen.isSettled()) return false;
            old = finest();
            REQUIRE(resources.edit(handle).resample(8 * TerrainChunks::CELLS + 1));
            resources.commit(handle);
            phase = 1;
            return false;
        }
        if (phase == 1) {
            // Each frame till it shows lists the old chunks; the frame it shows, only the new, the old removed.
            if (listed.owed > 0) {
                kept = kept && finest() == old;
                ++waited;
                return false;
            }
            shown = finest();
            for (const MeshHandle& mesh : shown) alive = alive && resources.isAlive(mesh);
            const TextureAsset* weights = resources.tryGet(resources.get(listed.chunks.front().material).layerWeights);
            painted = weights && weights->pixelData == resources.get(handle).weights;
            for (const MeshHandle& mesh : old) removed = removed && !resources.isAlive(mesh);
            // Given another grid again, then taken away while the new one is made.
            REQUIRE(resources.edit(handle).resample(4 * TerrainChunks::CELLS + 1));
            resources.commit(handle);
            phase = 2;
            return false;
        }
        if (phase == 2) {
            drawn = finest() == shown;
            game.scene().destroyEntity(ground);
            phase = 3;
            return false;
        }
        left = listed.chunks.empty();
        return true;
    });
    REQUIRE(ran > 0);
    CHECK(old.size() == 4u);
    CHECK(kept);
    CHECK(waited > 0);
    CHECK(shown.size() == 64u);
    CHECK(alive);
    CHECK(removed);
    CHECK(painted);
    CHECK(drawn);
    CHECK(left);
    bool gone = true;
    for (const MeshHandle& mesh : shown) gone = gone && !resources.isAlive(mesh);
    CHECK(gone);
    CHECK(resources.countOfType<MeshAsset>() == meshes);
}

TEST("a terrain of the largest grid and every plant layer arrives in play and under the cover, drawn whole once made, a stroke while it arrives holding none back, and is drawn as its asset is") {
    for (const bool covered : {false, true}) {
        Game game;
        ResourceManager& resources = game.resources();
        const uint32_t vertices = TerrainAsset::MAX_RESOLUTION;
        const uint32_t side     = (vertices - 1) / TerrainChunks::CELLS;
        // Every layer read over every square, none painted but where the stroke paints.
        TerrainAsset terrain = grassland(resources, vertices, 4.0f, 0);
        terrain.foliage.resize(TerrainAsset::MAX_FOLIAGE, terrain.foliage.front());
        for (size_t w = 0; w < terrain.weights.size(); ++w) {
            terrain.weights[w] = static_cast<uint8_t>((w * 2654435761u) >> 24);
        }
        const TerrainHandle handle = resources.add(std::move(terrain), "test:largest");
        addGround(game.scene(), handle);
        if (covered) game.engine().sceneChange().coverUntilReady();
        Watch& seen = watch(game);

        bool whole      = false;
        bool drawnWhole = false;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int frame) {
            const TerrainFrame& listed = *seen.frame().terrain;
            // None of it is drawn until all of it is made.
            if (!whole && !listed.chunks.empty()) {
                whole      = true;
                drawnWhole = listed.chunks.size() == side * side;
            }
            // A stroke while it arrives, on its first chunk and its last: the weights of each, and the first tile's plants.
            if (frame == 2) {
                TerrainAsset& edited = resources.edit(handle);
                std::fill(edited.weights.begin(), edited.weights.begin() + 16, uint8_t{7});
                std::fill(edited.weights.end() - 16, edited.weights.end(), uint8_t{9});
                paintTile(edited, 0, 0, 255);
                resources.commit(handle, everywhere(edited));
            }
            // Nothing owed, its every tile was read after the stroke, its chunk's weights with it.
            return whole && listed.owed == 0;
        });
        REQUIRE(ran > 0);
        CHECK(drawnWhole);
        const TerrainFrame& listed    = *seen.frame().terrain;
        const MaterialAsset& material = resources.get(listed.chunks.front().material);
        CHECK(resources.get(material.layerWeights).pixelData == resources.get(handle).weights);
        // Its first tile's plants as it was painted: 7 x 7 squares' worth of 4 a square meter, as every corner painted inside the tile asks.
        CHECK(listedCount(listed) == 49u * 4u);
    }
}

TEST("a terrain's tiles whose plants are drawn otherwise, or stand elsewhere, are grown again, every one") {
    Game game;
    ResourceManager& resources = game.resources();
    // Four chunks a side, or as many as the budget holds, 1 m squares growing a plant each, whatever the seed.
    const uint32_t vertices = std::min(4 * TerrainChunks::CELLS, sideFor(TerrainPlants::MAX_PLANT_DRAWS, 1)) + 1;
    TerrainAsset terrain = grassland(resources, vertices, 1.0f, 255);
    const TerrainHandle field = resources.add(std::move(terrain), "test:field");
    const MeshHandle other = resources.add(engineShape(EngineShapes::CUBE), "test:bush");
    addGround(game.scene(), field);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    // Settled, its part's material is told to sway, its mesh is swapped, then its seed moved, every tile's each time.
    std::vector<std::vector<glm::mat4>> stood;  // Where its plants stood each time it settled.
    bool all = true;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        const std::vector<TerrainPlantDraw> plants = listedPlants(*seen.frame().terrain);
        stood.push_back(standing(plants));
        if (stood.size() == 2) {
            for (const TerrainPlantDraw& plant : plants) all = all && plant.sway == 0.5f;
        }
        if (stood.size() == 3) {
            for (const TerrainPlantDraw& plant : plants) all = all && plant.mesh == other;
        }
        if (stood.size() == 4) return true;
        if (stood.size() == 1) {
            const MaterialHandle green = resources.findByName<MaterialAsset>("test:green");
            resources.edit(green).sway = 0.5f;
            resources.commit(green);
            return false;
        }
        TerrainAsset& edited = resources.edit(field);
        if (stood.size() == 2) edited.foliage[0].parts[0].mesh = other;
        else edited.foliage[0].seed += 1;
        resources.commit(field);
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(all);
    // Another seed stands every plant elsewhere, as many as before.
    const std::vector<glm::mat4>& before = stood[2];
    const std::vector<glm::mat4>& after  = stood[3];
    const auto earlier = [](const glm::mat4& a, const glm::mat4& b) {
        return std::lexicographical_compare(&a[0][0], &a[0][0] + 16, &b[0][0], &b[0][0] + 16);
    };
    bool moved = !after.empty() && after.size() == before.size();
    for (const glm::mat4& model : after) {
        moved = moved && !std::binary_search(before.begin(), before.end(), model, earlier);
    }
    CHECK(moved);
}

TEST("a terrain hidden, shown or moved keeps its plants listed, and is drawn as it now stands from that frame on") {
    Game game;
    ResourceManager& resources = game.resources();
    TerrainAsset terrain = grassland(resources, 2 * TerrainChunks::CELLS + 1, 1.0f, 255);
    const EntityId ground = addGround(game.scene(), resources.add(std::move(terrain), "test:field"));
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    // Made whole, then hidden for a frame, then shown, then moved.
    struct Drawn {
        size_t                chunks = 0;
        uint64_t              made   = 0;  // The first chunk's finest mesh's version.
        uint64_t              placed = 0;  // Its placement's revision.
        std::vector<uint64_t> revisions;
        std::set<uint32_t>    listed;
        std::set<uint32_t>    drawn;
    };
    std::vector<Drawn> frames;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (frames.empty() && !seen.isSettled()) return false;
        const uint64_t made = listed.chunks.empty() ? 0 : resources.get(listed.chunks[0].levels[0]).version();
        frames.push_back({
            listed.chunks.size(),
            made,
            listed.placements.empty() ? 0 : listed.placements[0].revision,
            revisionsOf(listed),
            listedSlots(listed),
            drawnPlants(seen.frame())
        });
        if (frames.size() == 1) game.scene().add(ground, Hidden{});
        if (frames.size() == 2) game.scene().remove<Hidden>(ground);
        if (frames.size() == 3) {
            Transform& pose = game.scene().get<Transform>(ground);
            pose.position = {10.0f, 2.0f, -5.0f};
            pose.rotation = glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
        }
        return frames.size() == 4;
    });
    REQUIRE(ran > 0);
    REQUIRE(frames[0].chunks == 4u);
    REQUIRE(!frames[0].drawn.empty());
    REQUIRE(frames[0].drawn == frames[0].listed);
    CHECK(frames[1].chunks == 0u);
    CHECK(frames[1].drawn.empty());
    CHECK(frames[1].revisions == frames[0].revisions);
    CHECK(frames[1].placed != frames[0].placed);
    // Shown: its chunks made as they were, and every plant listed as it was and drawn.
    CHECK(frames[2].chunks == 4u);
    CHECK(frames[2].made == frames[0].made);
    CHECK(frames[2].revisions == frames[0].revisions);
    CHECK(frames[2].drawn == frames[0].drawn);
    CHECK(frames[2].placed != frames[1].placed);
    CHECK(frames[3].revisions == frames[0].revisions);
    CHECK(frames[3].listed == frames[0].listed);
    const glm::mat4 lies = terrainModel(game.scene(), ground, game.scene().get<Transform>(ground));
    const PagedArray<glm::mat4>& models = seen.frame().visibility->objects.models;
    bool there = true;
    for (const uint32_t p : frames[3].listed) {
        there = there && models[p] == lies * seen.frame().terrain->plants[p].model;
    }
    CHECK(there);
}

TEST("terrains whose plant layers hold no plant take one page of plants between them, and the last such removed gives it back, the cull's columns too") {
    Game game;
    ResourceManager& resources = game.resources();
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    TerrainAsset terrain = grassland(resources, vertices, 20.0f, 0);
    TerrainAsset copy    = terrain;
    const EntityId near = addGround(game.scene(), resources.add(std::move(terrain), "test:near"));
    const EntityId far  = addGround(game.scene(), resources.add(std::move(copy), "test:far"));
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    const size_t page = PagedArray<TerrainPlantDraw>::PAGE;
    int phase = 0;
    // What the space holds once the first has gone, and the frame after the last goes, the cull's columns too.
    size_t last = 0;
    size_t left = std::numeric_limits<size_t>::max();
    size_t cull = std::numeric_limits<size_t>::max();
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& at = *seen.frame().terrain;
        const size_t pages     = at.plants.capacity();
        if (phase == 0 && at.owed == 0 && pages > 0) {
            game.scene().destroyEntity(near);
            phase = 1;
        } else if (phase == 1 && seen.isSettled()) {
            last = pages;
            game.scene().destroyEntity(far);
            phase = 2;
        } else if (phase == 2) {
            left = pages;
            cull = seen.frame().visibility->objects.models.capacity();
            return true;
        }
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(last == page);
    CHECK(left == 0u);
    CHECK(cull <= page);
}

TEST("an edit of a terrain makes again what it touched and nothing else") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, a meter between vertices: the first chunk lies where x and z are negative, the last where both are positive.
    const uint32_t vertices    = 2 * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = resources.add(grassland(resources, vertices, 1.0f, 0), "test:field");
    const MaterialHandle rock  = resources.add(MaterialAsset{}, "test:rock");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);

    // What a frame shows of what the terrain is made into: each chunk's finest mesh's version, the weight map's, where the plants stand and the runs they are listed in.
    struct Shown {
        std::vector<uint64_t>                      chunks;
        uint64_t                                   weights = 0;
        GridRegion                                 mapped;          ///< What the weight map says its last commit changed.
        bool                                       texels = false;  ///< The map holds the terrain's weights.
        std::vector<glm::mat4>                     plants;
        std::vector<std::pair<uint32_t, uint64_t>> groups;          ///< Each holding plants: where its run begins, and its revision.
    };
    const auto inLast = [](const std::vector<glm::mat4>& plants) {
        std::vector<glm::mat4> in;
        for (const glm::mat4& plant : plants) {
            if (plant[3].x > 0.0f && plant[3].z > 0.0f) in.push_back(plant);
        }
        return in;
    };
    // A dab in the middle of the first chunk, one in the last's and one in another's, clear of every other chunk's vertices.
    const float middle = 0.5f * static_cast<float>(TerrainChunks::CELLS);
    const TerrainBrush::Dab first = dabAt({-middle, -middle}, 6.0f);
    const TerrainBrush::Dab last  = dabAt({middle, middle}, 6.0f);
    const TerrainBrush::Dab other = dabAt({-middle, middle}, 6.0f);
    const std::vector<std::function<void(TerrainAsset&)>> edits = {
        [&](TerrainAsset& edited) {
            TerrainBrush::raise(edited, first, 2.0f);
            resources.commit(handle);
        },
        [&](TerrainAsset& edited) {
            TerrainBrush::paint(edited, last, 1);
            resources.commit(handle);
        },
        [&](TerrainAsset& edited) {
            TerrainBrush::grow(edited, last, 0, 1.0f);
            resources.commit(handle);
        },
        [&](TerrainAsset& edited) {
            TerrainBrush::grow(edited, first, 0, 1.0f);
            resources.commit(handle);
        },
        [&](TerrainAsset&) { resources.commit(handle); },
        // More is changed than the commit says.
        [&](TerrainAsset& edited) {
            edited.heights[vertex(edited, 5, 5)] = 3.0f;
            edited.foliage[0].density.assign(edited.foliage[0].density.size(), 255);
            resources.commit(handle, TerrainBrush::grow(edited, other, 0, 1.0f));
        },
        [&](TerrainAsset&) { resources.commit(handle, GridRegion{}); },
        [&](TerrainAsset&) { resources.commit(handle); },
        [&](TerrainAsset& edited) { resources.commit(handle, TerrainBrush::paint(edited, last, 2)); },
        [&](TerrainAsset& edited) {
            edited.layers[0]      = rock;
            edited.layerTiling[0] = 8.0f;
            resources.commit(handle, GridRegion{});
        },
    };
    std::vector<Shown> shown;
    MaterialHandle drawn;
    game.runUntil(FRAMES_AT_MOST, [&](int) {
        // The last edit is drawn from the next frame, so none is waited for.
        if (shown.size() == edits.size()) return true;
        const TerrainFrame& made = *seen.frame().terrain;
        if (!seen.isSettled()) return false;
        Shown now;
        for (const TerrainChunk& chunk : made.chunks) {
            now.chunks.push_back(resources.get(chunk.levels[0]).version());
        }
        drawn = made.chunks[0].material;
        const TextureAsset& map = resources.get(resources.get(drawn).layerWeights);
        now.weights = map.version();
        now.texels  = map.pixelData == resources.get(handle).weights;
        const auto changed = map.changedSince(shown.empty() ? 0 : shown.back().weights);
        if (changed && !changed->empty()) now.mapped = changed->front();
        now.plants = standing(listedPlants(made));
        for (const TerrainPlantGroup& group : made.plantGroups) {
            if (group.count > 0) now.groups.emplace_back(group.first, group.revision);
        }
        shown.push_back(now);
        edits[shown.size() - 1](resources.edit(handle));
        return false;
    });
    REQUIRE(shown.size() == edits.size());
    const Shown& whole     = shown[0];
    const Shown& raised    = shown[1];
    const Shown& painted   = shown[2];
    const Shown& grown     = shown[3];
    const Shown& both      = shown[4];
    const Shown& same      = shown[5];
    const Shown& said      = shown[6];
    const Shown& empty     = shown[7];
    const Shown& unsaid    = shown[8];
    const Shown& repainted = shown[9];
    REQUIRE(whole.chunks.size() == 4u);
    REQUIRE(raised.chunks.size() == 4u);

    const auto firstAlone = [](const Shown& later, const Shown& earlier) {
        return later.chunks[0] != earlier.chunks[0]
            && std::equal(later.chunks.begin() + 1, later.chunks.end(), earlier.chunks.begin() + 1);
    };
    const auto keeps = [](const Shown& later, const Shown& earlier) {
        return std::all_of(earlier.groups.begin(), earlier.groups.end(), [&](const auto& group) {
            return std::find(later.groups.begin(), later.groups.end(), group) != later.groups.end();
        });
    };
    // Heights raised in the first chunk: its meshes alone.
    CHECK(firstAlone(raised, whole));
    CHECK(raised.weights == whole.weights);
    // A layer painted: the weight map alone.
    CHECK(painted.weights != raised.weights);
    CHECK(painted.chunks == raised.chunks);
    // Grass grown in the last chunk: plants there, and no mesh or map.
    CHECK(whole.plants.empty());
    CHECK(painted.plants.empty());
    CHECK(!grown.plants.empty());
    CHECK(inLast(grown.plants).size() == grown.plants.size());
    CHECK(grown.chunks == painted.chunks);
    CHECK(grown.weights == painted.weights);
    // Then in the first: more plants, the last chunk's where they stood, listed as they were.
    CHECK(both.plants.size() > grown.plants.size());
    CHECK(inLast(both.plants) == grown.plants);
    CHECK(keeps(both, grown));
    CHECK(both.chunks == grown.chunks);
    // A version moved over the same terrain: nothing is made or listed again.
    CHECK(same.chunks == both.chunks);
    CHECK(same.weights == both.weights);
    CHECK(same.plants == both.plants);
    CHECK(same.groups == both.groups);
    // A commit that says where: what changed there alone is read.
    CHECK(said.plants.size() > same.plants.size());
    CHECK(keeps(said, same));
    CHECK(said.chunks == same.chunks);
    CHECK(empty.chunks == said.chunks);
    CHECK(empty.groups == said.groups);
    // One that says nothing: all of it is read.
    CHECK(firstAlone(unsaid, empty));
    CHECK(unsaid.plants.size() > empty.plants.size());
    CHECK(unsaid.weights == empty.weights);
    // Another layer painted there: the map's texels in its chunk alone.
    const auto n = static_cast<int>(TerrainChunks::CELLS);
    CHECK(repainted.weights != unsaid.weights);
    CHECK(repainted.mapped.i0 == n);
    CHECK(repainted.mapped.j0 == n);
    CHECK(repainted.texels);
    CHECK(repainted.chunks == unsaid.chunks);
    // Another material and tiling: drawn in the material that the chunks have.
    CHECK(seen.frame().terrain->chunks[0].material == drawn);
    CHECK(resources.get(drawn).layers[0] == rock);
    CHECK(resources.get(drawn).layerTiling[0] == glm::vec2(static_cast<float>(vertices - 1) / 8.0f));
}

TEST("a plant's coarser level taken away is drawn no more, though another mesh comes the same frame, and one made later is drawn") {
    Game game;
    ResourceManager& resources = game.resources();
    addGround(game.scene(), resources.add(grassland(resources, 33, 0.25f, 255), "test:meadow"));
    const auto giveLevel = [&](const char* name) {
        MeshAsset coarser = engineShape(EngineShapes::CUBE);
        coarser.drawnFrom = 1.0f;
        const MeshHandle made = resources.add(std::move(coarser), name);
        const MeshHandle tuft = resources.findByName<MeshAsset>("test:tuft");
        resources.edit(tuft).levels = {made};
        resources.commit(tuft);
        return made;
    };
    const MeshHandle level = giveLevel("test:level");
    TerrainWatch& seen     = watchTerrains(game);
    MeshHandle made;
    std::vector<MeshHandle> drawn;  // The level drawn once still, each time.
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        drawn.push_back(listedPlants(*seen.frame().terrain).front().levels[0]);
        if (drawn.size() == 1) {
            // As many meshes as before, none of them the level.
            resources.remove(level);
            resources.add(engineShape(EngineShapes::CUBE), "test:other");
        }
        if (drawn.size() == 2) made = giveLevel("test:later-level");
        return drawn.size() == 3;
    });
    REQUIRE(ran > 0);
    CHECK(drawn[0] == level);
    CHECK(!drawn[1]);
    CHECK(drawn[2] == made);
}

TEST("a plant's mesh changed in place, three times as large, is drawn by the bounds it has now") {
    Game game;
    ResourceManager& resources = game.resources();
    addGround(game.scene(), resources.add(grassland(resources, 33, 0.25f, 255), "test:meadow"));
    const MeshHandle tuft = resources.findByName<MeshAsset>("test:tuft");
    TerrainWatch& seen = watchTerrains(game);
    bool grown = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        if (grown) return true;
        MeshAsset& mesh = resources.edit(tuft);
        for (Vertex& point : mesh.vertices) point.position *= 3.0f;
        mesh.computeAndSetBounds();
        resources.commit(tuft);
        grown = true;
        return false;
    });
    REQUIRE(ran > 0);
    const Math::AABB& bounds = resources.get(tuft).bounds;
    const std::vector<TerrainPlantDraw> plants = listedPlants(*seen.frame().terrain);
    REQUIRE(!plants.empty());
    bool asItIs = true;
    for (const TerrainPlantDraw& plant : plants) {
        const Math::AABB now = Math::transform(plant.model, bounds);
        asItIs = asItIs && plant.bounds.min == now.min && plant.bounds.max == now.max;
    }
    CHECK(asItIs);
}

TEST("a stroke makes again the chunk under its center the frame it lands, and the rest it moved nearest it first, each once, in play and with the world still") {
    // Sixteen chunks a side, 1 m squares; a dab clear of the rim, moving many chunks.
    const uint32_t vertices = 16 * TerrainChunks::CELLS + 1;
    const auto n = static_cast<int>(TerrainChunks::CELLS);
    for (const int steps : {1, 0}) {
        Game game;
        ResourceManager& resources = game.resources();
        const TerrainHandle handle = resources.add(flat(vertices, static_cast<float>(vertices - 1)), "test:hills");
        addGround(game.scene(), handle);
        TerrainWatch& seen = watchTerrains(game);

        GridRegion touched;
        std::vector<uint64_t> was;
        std::vector<std::vector<uint32_t>> made;  // Per frame from the dab's, the chunks made again.
        int dabbed = -1;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int frame) {
            const TerrainFrame& at = *seen.frame().terrain;
            std::vector<uint64_t> now;
            for (const TerrainChunk& chunk : at.chunks) now.push_back(resources.get(chunk.levels[0]).version());
            if (dabbed >= 0 && frame > dabbed) {
                std::vector<uint32_t> moved;
                for (uint32_t c = 0; c < now.size(); ++c) {
                    if (now[c] != was[c]) moved.push_back(c);
                }
                made.push_back(moved);
            }
            was = now;
            if (dabbed >= 0) return seen.isSettled();
            if (!seen.isSettled()) return false;
            TerrainAsset& edited = resources.edit(handle);
            touched = TerrainBrush::raise(edited, dabAt({-40.0f, 30.0f}, 150.0f), 1.0f);
            resources.commit(handle, touched);
            dabbed = frame;
            return false;
        }, steps);
        REQUIRE(ran > 0);
        REQUIRE(!made.empty());

        // What it moved: each chunk whose meshes read a height it raised.
        const TerrainAsset& terrain = resources.get(handle);
        const auto per = static_cast<int>(TerrainChunks::perSide(terrain.resolution));
        std::set<uint32_t> raised;
        for (int c = 0; c < per * per; ++c) {
            const int i0 = (c % per) * n - 1;
            const int j0 = (c / per) * n - 1;
            bool any     = false;
            for (int j = std::max(j0, 0); j <= std::min(j0 + n + 2, per * n); ++j) {
                for (int i = std::max(i0, 0); i <= std::min(i0 + n + 2, per * n); ++i) {
                    any = any || terrain.heights[vertex(terrain, i, j)] != 0.0f;
                }
            }
            if (any) raised.insert(static_cast<uint32_t>(c));
        }
        const int ci = (touched.i0 + touched.i1) / 2;
        const int cj = (touched.j0 + touched.j1) / 2;
        const auto distance = [&](uint32_t c) {
            const int64_t di = static_cast<int>(c) % per * n + n / 2 - ci;
            const int64_t dj = static_cast<int>(c) / per * n + n / 2 - cj;
            return di * di + dj * dj;
        };
        const auto under = static_cast<uint32_t>(cj / n * per + ci / n);
        REQUIRE(raised.size() > 1);

        // The one under it in its frame; nearer ones never after farther, and each it moved once.
        CHECK(std::find(made[0].begin(), made[0].end(), under) != made[0].end());
        std::set<uint32_t> all;
        bool nearer = true;
        bool once   = true;
        int64_t farthest = 0;
        for (const std::vector<uint32_t>& frame : made) {
            int64_t nearest = std::numeric_limits<int64_t>::max();
            for (const uint32_t c : frame) {
                nearest  = std::min(nearest, distance(c));
                once     = once && all.insert(c).second;
            }
            nearer = nearer && (frame.empty() || nearest >= farthest);
            for (const uint32_t c : frame) farthest = std::max(farthest, distance(c));
        }
        CHECK(nearer);
        CHECK(once);
        CHECK(all == raised);
    }
}

TEST("under the cover a frame begins every chunk of a terrain, and in play one for each of the pool's workers") {
    uint32_t side = 1;
    while (size_t{side} * side <= Vkm::Platform::workerCount()) side *= 2;
    const uint32_t squares = side * TerrainChunks::CELLS;
    for (const bool covered : {false, true}) {
        World world;
        addGround(world.scene, world.resources.add(flat(squares + 1, static_cast<float>(squares)), "test:field"));
        TerrainSystem terrains;
        // What is owed after a frame of plenty of time, in which no task ends.
        const auto owed = [&] {
            const HeldWorkers held;
            world.clock.beginFrame();
            world.work.beginFrame(world.clock.frameBegan(), 60.0f, covered);
            terrains.update(world);
            return world.terrain->owed;
        };
        const uint32_t begun = owed();
        CHECK(begun - owed() == (covered ? side * side : Vkm::Platform::workerCount()));
    }
}

TEST("frames with no time for work ahead of need still make a terrain and grow its plants, under the loading cover and in play, and what it owes never rises meanwhile: its chunks, its showing and, where it has a plant layer, its tiles") {
    // Two chunks a side, 1 m squares, a plant a square or no layer.
    const uint32_t squares = 2 * TerrainChunks::CELLS;
    const uint32_t chunks  = 4;
    const uint32_t tiles   = squares * squares / (TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE);
    for (const bool covered : {true, false}) {
        for (const bool planted : {true, false}) {
            World world;
            TerrainAsset terrain = planted
                ? grassland(world.resources, squares + 1, 1.0f, 255)
                : flat(squares + 1, static_cast<float>(squares));
            addGround(world.scene, world.resources.add(std::move(terrain), "test:field"));
            std::vector<uint32_t> owed;
            size_t drawn = 0;
            size_t grown = 0;
            settleWithNoTime(world, covered, [&](const TerrainFrame& at) {
                owed.push_back(at.owed);
                drawn = at.chunks.size();
                grown = listedCount(at);
            });
            CHECK(drawn == chunks);
            CHECK(grown == (planted ? size_t{squares} * squares : 0u));
            CHECK(owed.front() <= chunks + 1 + (planted ? tiles : 0));
            CHECK(std::is_sorted(owed.rbegin(), owed.rend()));
        }
    }
}
