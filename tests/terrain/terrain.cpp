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
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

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
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/render/lod.h"
#include "ecs/component/render/mesh.h"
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
#include "system/terrain/terrain_plant_space.h"
#include "system/terrain/terrain_plants.h"
#include "system/terrain/terrain_system.h"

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

// Whether the plants' space has every page it is made with, so a stroke lists in its frame.
bool spaceMade(const TerrainFrame& frame) { return frame.plants.capacity() >= TerrainPlantSpace::LENGTH; }

std::vector<uint64_t> revisionsOf(const TerrainFrame& frame) {
    std::vector<uint64_t> revisions;
    for (const TerrainPlantGroup& group : frame.plantGroups) revisions.push_back(group.revision);
    return revisions;
}

EntityId addCrate(Scene& scene, const glm::vec3& at) {
    const EntityId id = scene.createEntity();
    Transform pose;
    pose.position = at;
    scene.add(id, pose);
    scene.add(id, Rigidbody{});
    ColliderPart part;
    part.shape       = ColliderShape::Box;
    part.halfExtents = glm::vec3(0.5f);
    Collider collider;
    collider.parts = {part};
    scene.add(id, collider);
    return id;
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

TEST("strongestLayerAt names the layer of the largest share where the drawing blends the vertices round a point, the lower of equal shares, and none for a terrain with a fault") {
    TerrainAsset terrain = paintedAround();

    CHECK(terrain.strongestLayerAt(0.0f, 0.0f) == 2u);
    CHECK(terrain.strongestLayerAt(0.4f, 0.0f) == 2u);
    CHECK(terrain.strongestLayerAt(0.6f, 0.0f) == 3u);
    CHECK(terrain.strongestLayerAt(0.5f, 0.0f) == 2u);
    // A fifth of each painted vertex is left at 0.5 m along X and 0.6 m along Z, and the rest is the ground's.
    CHECK(terrain.strongestLayerAt(0.5f, 0.6f) == 0u);
    CHECK(terrain.strongestLayerAt(-1e3f, 0.0f) == 0u);
    CHECK(terrain.strongestLayerAt(1e3f, 1e3f) == 0u);

    terrain.weights.pop_back();
    CHECK(!terrain.strongestLayerAt(0.0f, 0.0f));
    TerrainAsset sizeless = paintedAround();
    sizeless.size = 0.0f;
    CHECK(!sizeless.strongestLayerAt(0.0f, 0.0f));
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

TEST("terrainLayerAt reads a point of the world on a terrain through its entity's place and turn, at any height, and none for an entity without a terrain") {
    World world;
    Transform placed;
    placed.position = {10.0f, 2.0f, 0.0f};
    placed.rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    const EntityId ground = world.scene.createEntity();
    world.scene.add(ground, placed);
    world.scene.add(ground, Terrain{world.resources.add(paintedAround(), "test:painted")});
    const EntityId bare = world.scene.createEntity();
    world.scene.add(bare, placed);

    // The vertex at 1 m along the terrain's X is 1 m along the world's -Z of its entity, turned a quarter about up.
    CHECK(terrainLayerAt(world.scene, world.resources, ground, {10.0f, 2.0f, -1.0f}) == 3u);
    CHECK(terrainLayerAt(world.scene, world.resources, ground, {10.0f, -40.0f, -1.0f}) == 3u);
    CHECK(terrainLayerAt(world.scene, world.resources, ground, {11.0f, 2.0f, 0.0f}) == 0u);
    CHECK(terrainLayerAt(world.scene, world.resources, ground, {10.0f, 2.0f, 0.0f}) == 2u);
    CHECK(!terrainLayerAt(world.scene, world.resources, bare, {10.0f, 2.0f, 0.0f}));
    CHECK(!terrainLayerAt(world.scene, world.resources, EntityId{}, {10.0f, 2.0f, 0.0f}));
}

TEST("groundSoundAt gives a terrain's strongest layer's sound at a point, the entity's own where the terrain names none for the layer, and none for a ground without") {
    World world;
    const EntityId ground = world.scene.createEntity();
    world.scene.add(ground, Transform{});
    Terrain terrain{world.resources.add(paintedAround(), "test:painted")};
    terrain.groundSounds.resize(3);
    world.scene.add(ground, terrain);
    const Terrain& held = world.scene.get<Terrain>(ground);
    const auto soundAt = [&](float x) {
        return groundSoundAt(world.scene, world.resources, ground, {x, 0.0f, 0.0f});
    };

    // Layer 2 in the middle, and 3, for which there is no entry, a meter along X.
    CHECK(soundAt(0.0f) == &held.groundSounds[2]);
    CHECK(soundAt(-10.0f) == &held.groundSounds[0]);
    CHECK(soundAt(1.0f) == nullptr);
    world.scene.add(ground, GroundSound{});
    CHECK(soundAt(1.0f) == world.scene.tryGet<GroundSound>(ground));
    CHECK(soundAt(0.0f) == &held.groundSounds[2]);
    CHECK(groundSoundAt(world.scene, world.resources, EntityId{}, glm::vec3(0.0f)) == nullptr);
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

TEST("a dense layer grows all it asks, past MAX_PLANT_DRAWS every square's ask is thinned alike, and past MAX_TILE_DRAWS a tile's, each said once") {
    // A layer painted full over a flat terrain, or within two tiles of it alone: the plants listed once it owes nothing.
    auto grown = [](uint32_t resolution, float size, float perSquareMeter, bool twoTiles = false) {
        Game game;
        TerrainAsset terrain = grassland(game.resources(), resolution, perSquareMeter, twoTiles ? 0 : 255);
        terrain.size = size;
        if (twoTiles) {
            paintTile(terrain, 0, 0, 255);
            paintTile(terrain, 2, 0, 255);
        }
        addGround(game.scene(), game.resources().add(std::move(terrain), "test:meadow"));
        TerrainWatch& seen = watchTerrains(game);
        REQUIRE(settle(game, seen) > 0);
        return listedCount(*seen.frame().terrain);
    };
    const size_t budget  = TerrainPlants::MAX_PLANT_DRAWS;
    const size_t tile    = TerrainSystem::MAX_TILE_DRAWS;
    const size_t squares = TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE;

    // 2 m squares asking a whole number each, two at the least: half the budget, then a quarter, no tile past its own.
    const uint32_t few = sideFor(budget / 2, 2);
    const size_t half  = budget / 2 / (few * few);
    REQUIRE(half * squares <= tile);
    CHECK(grown(few + 1, 2.0f * few, static_cast<float>(half) / 4.0f) == budget / 2);
    CHECK(grown(few + 1, 2.0f * few, static_cast<float>(half) / 8.0f) == budget / 4);
    CHECK(countInLog("draws every terrain's plants make together") == 0);

    // Twice the budget: each square grows half its ask, the budget whole.
    const uint32_t many = sideFor(2 * budget, 2);
    const size_t twice  = 2 * budget / (many * many);
    REQUIRE(twice * squares / 2 <= tile);
    CHECK(grown(many + 1, 2.0f * many, static_cast<float>(twice) / 4.0f) == budget);
    CHECK(countInLog("draws every terrain's plants make together") == 1);

    // 1 m squares, two tiles painted within themselves, their 7 x 7 squares' worth, each asking twice its own: each grows its own, give or take a plant a square, under the budget.
    REQUIRE(4 * tile <= budget);
    const size_t two = grown(33, 32.0f, static_cast<float>(2 * tile) / 49.0f, true);
    CHECK(two + 2 * squares >= 2 * tile);
    CHECK(two <= 2 * (tile + squares));
    CHECK(countInLog("such a tile grows that many") == 1);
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

TEST("past MAX_PLANT_DRAWS a stroke grows what it paints at the share its paint asks, the rest thinned to it in turn, never past twice the budget") {
    // Eight chunks a side, 2 m squares: each column of chunks painted full asks about the budget, a tile no more than MAX_TILE_DRAWS.
    const uint32_t vertices = 8 * TerrainChunks::CELLS + 1;
    const float size = 2.0f * static_cast<float>(vertices - 1);
    const size_t budget = TerrainPlants::MAX_PLANT_DRAWS;
    const float columnSquares  = static_cast<float>(TerrainChunks::CELLS * (vertices - 1));
    const float perSquareMeter = static_cast<float>(budget) / (columnSquares * 4.0f);
    const float tileSquares    = TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE;
    REQUIRE(perSquareMeter * 4.0f * tileSquares <= TerrainSystem::MAX_TILE_DRAWS);
    const auto paint = [&](TerrainAsset& terrain, uint32_t column) {
        for (uint32_t j = 0; j < vertices; ++j) {
            for (uint32_t i = column * TerrainChunks::CELLS; i <= (column + 1) * TerrainChunks::CELLS; ++i) {
                terrain.foliage[0].density[static_cast<size_t>(j) * vertices + i] = 255;
            }
        }
    };
    const auto prairie = [&](ResourceManager& resources) {
        TerrainAsset terrain = grassland(resources, vertices, perSquareMeter, 0);
        terrain.size = size;
        return terrain;
    };
    // Made whole, a column of chunks painted and listed whole; then two more painted a frame apart, each shown by the next; then frames until it owes nothing and lists nothing anew.
    const uint32_t columns = 3;
    std::vector<size_t> count;
    std::vector<glm::mat4> stroked;
    {
        Game game;
        const TerrainHandle handle = game.resources().add(prairie(game.resources()), "test:prairie");
        addGround(game.scene(), handle);
        TerrainWatch& seen = watchTerrains(game);
        const auto look = [&] { count.push_back(listedCount(*seen.frame().terrain)); };
        uint32_t column = 0;
        const auto stroke = [&] {
            paint(game.resources().edit(handle), column++);
            game.resources().commit(handle);
        };
        bool whole = false;
        bool first = false;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
            if (!whole) {
                whole = seen.isSettled();
                if (whole) stroke();
                return false;
            }
            first = first || seen.isSettled();
            if (!first) return false;
            look();
            if (column == columns) return seen.isSettled();
            stroke();
            return false;
        });
        REQUIRE(ran > 0);
        stroked = standing(listedPlants(*seen.frame().terrain));
    }
    std::vector<glm::mat4> loaded;
    {
        Game game;
        TerrainAsset terrain = prairie(game.resources());
        for (uint32_t column = 0; column < columns; ++column) paint(terrain, column);
        addGround(game.scene(), game.resources().add(std::move(terrain), "test:prairie"));
        TerrainWatch& seen = watchTerrains(game);
        REQUIRE(settle(game, seen) > 0);
        loaded = standing(listedPlants(*seen.frame().terrain));
    }
    REQUIRE(count.size() > columns);

    // The first column, past the budget with its neighbor's rim, grows at the share they ask: the budget, give or take a plant a square it paints.
    const size_t painted = static_cast<size_t>(TerrainChunks::CELLS + 1) * (vertices - 1);
    CHECK(count[0] + painted >= budget);
    CHECK(count[0] <= budget + painted);
    // Each stroke's share thins the rest in turn, never past twice the budget meanwhile.
    for (const size_t held : count) CHECK(held <= 2 * budget);
    // And, once it owes nothing, every square holds the share the paint asks: the plants a load of it grows.
    REQUIRE(!loaded.empty());
    CHECK(stroked == loaded);
}

TEST("a stroke that takes the terrain past MAX_PLANT_DRAWS grows its plants at the share its paint leaves") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, 1 m squares, each tile painted within itself: two chunks ask the budget, the stroke half as much again.
    const uint32_t side = TerrainChunks::CELLS / TerrainSystem::PLANT_TILE;
    const size_t   ask  = TerrainPlants::MAX_PLANT_DRAWS / (2 * side * side);
    REQUIRE(ask <= TerrainSystem::MAX_TILE_DRAWS);
    TerrainAsset terrain = grassland(resources, 2 * TerrainChunks::CELLS + 1, static_cast<float>(ask) / 49.0f, 0);
    const auto paintChunk = [&](TerrainAsset& painted, uint32_t ci, uint32_t cj) {
        for (uint32_t t = 0; t < side * side; ++t) paintTile(painted, ci * side + t % side, cj * side + t / side, 255);
    };
    paintChunk(terrain, 0, 0);
    paintChunk(terrain, 1, 0);
    const TerrainHandle handle = resources.add(std::move(terrain), "test:meadow");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    std::vector<uint32_t> grown;  // The plants of each tile the stroke painted.
    size_t groups = 0;
    // The world still.
    REQUIRE(game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (groups > 0) {
            grown.clear();
            for (size_t g = groups; g < listed.plantGroups.size(); ++g) grown.push_back(listed.plantGroups[g].count);
            return grown.size() == side * side;
        }
        if (!seen.isSettled()) return false;
        groups = listed.plantGroups.size();
        const auto n = static_cast<int>(TerrainChunks::CELLS);
        paintChunk(resources.edit(handle), 0, 1);
        resources.commit(handle, GridRegion{0, n, n, 2 * n});
        return false;
    }, 0) > 0);
    // Two thirds of its ask, give or take a plant a square.
    for (const uint32_t count : grown) CHECK(count <= ask * 2 / 3 + TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE);
}

TEST("terrains painted a frame apart, each asking what all before it do, list no more than twice MAX_PLANT_DRAWS while those before them are not thinned: a tile that would pass it waits, asking no more room, and grows once they are") {
    // One chunk each of 1 m squares, painted whole, so each share is a power of two and each tile grows its ask exactly: the first asks the budget, then each painted asks what all before it do, made at once under its stroke. The workers held, none is thinned: the first holds the budget, the next two half of it each, and the last would pass twice it.
    const size_t budget  = TerrainPlants::MAX_PLANT_DRAWS;
    const uint32_t cells = TerrainChunks::CELLS;
    const float full     = static_cast<float>(budget) / static_cast<float>(cells * cells);
    REQUIRE(Vkm::Platform::workerCount() > 0);
    Game game;
    ResourceManager& resources = game.resources();
    std::vector<TerrainHandle> fields;
    for (const float perSquareMeter : {full, full, 2.0f * full, 4.0f * full}) {
        const uint8_t density  = fields.empty() ? 255 : 0;
        const std::string name = "test:field" + std::to_string(fields.size());
        fields.push_back(resources.add(grassland(resources, cells + 1, perSquareMeter, density), name));
        // With no collider: its triangles would be built on the workers this holds.
        const EntityId ground = game.scene().createEntity();
        game.scene().add(ground, Transform{});
        game.scene().add(ground, Terrain{fields.back(), true});
    }
    TerrainWatch& seen = watchTerrains(game);
    // A job with work runs a piece within these frames, whatever is left: the plants' pages job among them.
    const int waits = static_cast<int>(FrameWork::PROGRESS_FRAMES) + 1;

    std::optional<HeldWorkers> held;

    size_t painted = 1;
    int    since    = 0;  // Frames since the last was painted.
    size_t reached  = 0;  // Listed the frame the last was painted in.
    size_t room     = 0;  // The plants' space as they settled.
    size_t roomThen = 0;  // And frames after the last was painted, the workers still held.
    size_t most     = 0;  // Listed in any frame from the first stroke on.
    bool released = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& frame = *seen.frame().terrain;
        if (!held) {
            if (!seen.isSettled()) return false;
            room = frame.plants.capacity();
            held.emplace();
        }
        most = std::max(most, listedCount(frame));
        if (painted < fields.size()) {
            TerrainAsset& edited = resources.edit(fields[painted]);
            std::fill(edited.foliage[0].density.begin(), edited.foliage[0].density.end(), uint8_t{255});
            resources.commit(fields[painted], everywhere(edited));
            ++painted;
            return false;
        }
        if (released) return seen.isSettled();
        if (since++ == 0) reached = listedCount(frame);
        if (since < waits) return false;
        roomThen = frame.plants.capacity();
        held->release();
        released = true;
        return false;
    });
    REQUIRE(ran > 0);
    // The last's tiles came within a tile of twice the budget and waited, the space asked for no page; settled, all grow the budget.
    CHECK(reached + TerrainSystem::MAX_TILE_DRAWS > 2 * budget);
    CHECK(roomThen == room);
    CHECK(most <= 2 * budget);
    CHECK(listedCount(*seen.frame().terrain) == budget);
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

TEST("a terrain waits for each of its meshes and its weight map, left as they are while they go up: a stroke meanwhile is drawn once it shows") {
    for (const bool meshesFirst : {true, false}) {
        Game game;
        Uploader* uploader = nullptr;
        const TerrainHandle handle = oneChunk(game, uploader);
        ResourceManager& resources = game.resources();
        TerrainWatch& seen = watchTerrains(game);
        const auto made = [&] { return std::pair(resources.revision<MeshAsset>(), resources.revision<TextureAsset>()); };
        // A job that waited PROGRESS_FRAMES frames runs a piece whatever is left: within these a chunk that began would be read, its weights copied.
        const size_t waits = FrameWork::PROGRESS_FRAMES + 1;
        // One kind is taken first. Made whole, a stroke of heights and paint; then the other kind, once none of the first is taken any longer.
        uploader->take(meshesFirst, !meshesFirst);
        std::vector<size_t> listed;
        std::pair<uint64_t, uint64_t> was;
        bool kept = true;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
            const TerrainFrame& at = *seen.frame().terrain;
            if (listed.empty() && (at.working > 0 || at.owed != 1)) return false;
            if (listed.size() == waits + 4) return at.chunks.empty() || seen.isSettled();
            listed.push_back(at.chunks.size());
            if (listed.size() == 2) {
                TerrainAsset& edited = resources.edit(handle);
                const TerrainBrush::Dab dab = dabAt({0.0f, 0.0f}, 6.0f);
                GridRegion touched = TerrainBrush::raise(edited, dab, 4.0f);
                touched.add(TerrainBrush::paint(edited, dab, 1));
                resources.commit(handle, touched);
                was = made();
            }
            if (at.chunks.empty()) kept = kept && (listed.size() < 2 || made() == was);
            const bool other = listed.size() >= 2 + waits;
            const bool first = listed.size() < 2;
            uploader->take(meshesFirst ? first : other, meshesFirst ? other : first);
            return false;
        });
        REQUIRE(ran > 0);
        std::vector<size_t> shows(waits + 4, 0);
        shows[waits + 3] = 1;
        CHECK(listed == shows);
        CHECK(kept);
        REQUIRE(seen.frame().terrain->chunks.size() == 1u);
        CHECK_NEAR(seen.frame().terrain->chunks.front().bounds.max.y, 4.0f, 1e-3f);
    }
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

TEST("a terrain arriving with plants owes its chunks, then its tiles, until the frame its last tile is listed, the plants' space made whole at once, its pages made before") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, 1 m squares, no square of theirs thinned.
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    const size_t squares    = TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE;
    const size_t tilesASide = (vertices - 1) / TerrainSystem::PLANT_TILE;
    const size_t tiles      = tilesASide * tilesASide;
    const size_t asked      = tileAsk(tiles);
    TerrainAsset terrain = grassland(resources, vertices, static_cast<float>(asked / squares), 255);
    addGround(game.scene(), resources.add(std::move(terrain), "test:field"));
    addEye(game.scene());
    Watch& seen = watch(game);

    std::vector<uint32_t> owed;
    std::vector<size_t>   listed;
    std::vector<size_t>   space;  // The plants' space, its pages, and the cull's.
    std::vector<size_t>   slots;
    std::vector<size_t>   columns;
    game.runUntil(FRAMES_AT_MOST, [&](int) {
        owed.push_back(seen.frame().terrain->owed);
        listed.push_back(listedCount(*seen.frame().terrain));
        space.push_back(seen.frame().terrain->plants.size());
        slots.push_back(seen.frame().terrain->plants.capacity());
        columns.push_back(seen.frame().visibility ? seen.frame().visibility->objects.models.capacity() : 0u);
        return owed.back() == 0;
    });
    REQUIRE(owed.back() == 0u);
    // The first frame owing nothing is the one its last tile is listed in.
    CHECK(listed.back() == tiles * asked);
    // The space is made as long as it is the frame the first lists, its pages, the plants' and the cull's, made before it, and a tile listed makes none.
    REQUIRE(columns.back() >= slots.back());
    const auto begun = std::find_if(space.begin(), space.end(), [](size_t s) { return s > 0; });
    const auto first = static_cast<size_t>(begun - space.begin());
    REQUIRE(first < space.size());
    CHECK(space[first] == TerrainPlantSpace::LENGTH);
    CHECK(std::all_of(space.begin() + first, space.end(), [&](size_t s) { return s == space[first]; }));
    CHECK(slots[first] >= TerrainPlantSpace::LENGTH);
    CHECK(std::all_of(slots.begin() + first, slots.end(), [&](size_t s) { return s == slots[first]; }));
}

TEST("a terrain arriving under the loading cover is made while it covers, and drawn whole") {
    Game game;
    ResourceManager& resources = game.resources();
    // Eight chunks a side, every tile asking a quarter of what a tile may make.
    const uint32_t vertices = 8 * TerrainChunks::CELLS + 1;
    const size_t squares    = TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE;
    const auto perSquare    = static_cast<float>(TerrainSystem::MAX_TILE_DRAWS / 4 / squares);
    TerrainAsset terrain    = grassland(resources, vertices, perSquare, 255);
    addGround(game.scene(), resources.add(std::move(terrain), "test:field"));
    addEye(game.scene());
    game.engine().sceneChange().coverUntilReady();
    Watch& seen = watch(game);

    bool covered = true;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        covered = covered && (listed.owed == 0 || game.engine().sceneChange().covered());
        return listed.owed == 0;
    });
    REQUIRE(ran > 0);
    CHECK(covered);
    CHECK(seen.frame().terrain->chunks.size() == 8u * 8u);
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

    // Settled, its part's mesh is swapped, then its seed moved, every tile's each time.
    std::vector<std::vector<glm::mat4>> stood;  // Where its plants stood each time it settled.
    bool all = true;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        const std::vector<TerrainPlantDraw> plants = listedPlants(*seen.frame().terrain);
        stood.push_back(standing(plants));
        if (stood.size() == 2) {
            for (const TerrainPlantDraw& plant : plants) all = all && plant.mesh == other;
        }
        if (stood.size() == 3) return true;
        TerrainAsset& edited = resources.edit(field);
        if (stood.size() == 1) edited.foliage[0].parts[0].mesh = other;
        else edited.foliage[0].seed += 1;
        resources.commit(field);
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(all);
    // Another seed stands every plant elsewhere, as many as before.
    const std::vector<glm::mat4>& before = stood[1];
    const std::vector<glm::mat4>& after  = stood[2];
    const auto earlier = [](const glm::mat4& a, const glm::mat4& b) {
        return std::lexicographical_compare(&a[0][0], &a[0][0] + 16, &b[0][0], &b[0][0] + 16);
    };
    bool moved = !after.empty() && after.size() == before.size();
    for (const glm::mat4& model : after) {
        moved = moved && !std::binary_search(before.begin(), before.end(), model, earlier);
    }
    CHECK(moved);
}

TEST("a plant group's levels handed over go on across a mesh spawned and one destroyed, none begun again") {
    Game game;
    ResourceManager& resources = game.resources();
    TerrainAsset terrain = flat(33, 32.0f);
    TerrainFoliage grass;
    const MaterialHandle green = resources.add(MaterialAsset{}, "test:green");
    const MeshHandle tuft = resources.add(engineShape(EngineShapes::CUBE), "test:tuft");
    grass.parts.push_back({tuft, green, glm::mat4(1.0f)});
    grass.density.assign(33 * 33, 255);
    grass.perSquareMeter = 0.25f;
    grass.maxDistance    = 1000.0f;
    terrain.foliage.push_back(grass);
    resources.add(engineShape(EngineShapes::CUBE), LOD::levelName("test:tuft", 1));
    addGround(game.scene(), resources.add(std::move(terrain), "test:meadow"));
    // An eye far enough that every plant draws its coarser level, then over the first group, which hands its levels over to the finest.
    const EntityId eye = game.scene().createEntity();
    Transform at;
    at.position = {0.0f, 2.0f, 200.0f};
    game.scene().add(eye, at);
    game.scene().add(eye, Camera{});
    const MeshHandle box = resources.add(engineShape(EngineShapes::CUBE), "test:box");
    Watch& seen = watch(game);

    // How far the first group's first plant has faded its new level in, each frame from the one the eye comes over it.
    std::vector<float> shown;
    EntityId spawned;
    int listedFor = 0;
    game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        const bool shows = !listed.plantGroups.empty() && listed.plantGroups[0].count > 0;
        if (!shows || !seen.frame().visibility) return false;
        if (++listedFor == 2) game.scene().get<Transform>(eye).position = {-12.0f, 2.0f, -12.0f};
        if (listedFor <= 2) return false;
        const ObjectFade& fade = seen.frame().visibility->objects.fades[listed.plantGroups[0].first];
        shown.push_back(fade.next ? fade.amount : 1.0f);
        if (shown.size() == 4) {
            spawned = game.scene().createEntity();
            game.scene().add(spawned, Transform{});
            Mesh mesh;
            mesh.mesh     = box;
            mesh.material = green;
            game.scene().add(spawned, mesh);
        }
        if (shown.size() == 8) game.scene().destroyEntity(spawned);
        return shown.back() >= 1.0f;
    });
    REQUIRE(shown.size() > 12u);
    // Each frame a frame's share further, through the frames the mesh came and went.
    const float each = shown[1] - shown[0];
    REQUIRE(each > 0.0f);
    bool rising = true;
    for (size_t f = 1; f + 1 < shown.size(); ++f) {
        rising = rising && std::abs(shown[f] - shown[f - 1] - each) < 1e-4f;
    }
    CHECK(rising);
}

TEST("a hidden terrain lists no chunk and draws no plant, its plants kept listed, and draws every one the frame it is shown, made as they were, its placement moved each time") {
    Game game;
    ResourceManager& resources = game.resources();
    TerrainAsset terrain = grassland(resources, 2 * TerrainChunks::CELLS + 1, 1.0f, 255);
    const EntityId ground = addGround(game.scene(), resources.add(std::move(terrain), "test:field"));
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    // Made whole, then hidden for a frame, then shown.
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
        return frames.size() == 3;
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
}

TEST("a terrain moved lists none of its plants again, and they are drawn where it lies the frame it moves") {
    Game game;
    ResourceManager& resources = game.resources();
    TerrainAsset terrain = grassland(resources, 2 * TerrainChunks::CELLS + 1, 1.0f, 255);
    const EntityId ground = addGround(game.scene(), resources.add(std::move(terrain), "test:field"));
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    std::vector<uint64_t> before;
    bool placed = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (before.empty()) {
            if (!seen.isSettled()) return false;
            Transform& pose = game.scene().get<Transform>(ground);

            before        = revisionsOf(listed);
            pose.position = {10.0f, 2.0f, -5.0f};
            pose.rotation = glm::angleAxis(0.5f, glm::vec3(0.0f, 1.0f, 0.0f));
            return false;
        }
        CHECK(revisionsOf(listed) == before);
        const glm::mat4 lies = terrainModel(game.scene(), ground, game.scene().get<Transform>(ground));
        const PagedArray<glm::mat4>& models = seen.frame().visibility->objects.models;
        placed = !listedSlots(listed).empty();
        for (const uint32_t p : listedSlots(
            listed
        )) placed = placed && models[p] == lies * listed.plants[p].model;
        return true;
    });
    REQUIRE(ran > 0);
    CHECK(placed);
}

TEST("the cull draws a terrain's plants as its runs hold them every frame: a tile thinned into a smaller run, and the only terrain listed gone the frame another lists its first tile") {
    Game game;
    ResourceManager& resources = game.resources();
    const uint32_t vertices    = 2 * TerrainChunks::CELLS + 1;
    const auto oneTile = [&](uint8_t density, const std::string& name) {
        TerrainAsset terrain = grassland(resources, vertices, 3.0f, 0);
        paintTile(terrain, 1, 1, density);
        return resources.add(std::move(terrain), name);
    };
    const TerrainHandle first  = oneTile(255, "test:first");
    const EntityId firstGround = addGround(game.scene(), first);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    // Settled, thinned by a stroke past what its run keeps; settled again, another terrain arriving, and the first gone the frame the other lists its tile (each terrain's one tile a group).
    int step = 0;
    bool drawnListed = true;
    uint32_t room    = 0;
    uint32_t smaller = 0;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        drawnListed = drawnListed && drawnPlants(seen.frame()) == listedSlots(listed);
        size_t holding = 0;
        for (const TerrainPlantGroup& group : listed.plantGroups) holding += group.count > 0 ? 1 : 0;
        if (step == 0 && seen.isSettled()) {
            room = listed.plantGroups[0].room;
            TerrainAsset& edited = resources.edit(first);
            paintTile(edited, 1, 1, 20);
            resources.commit(first);
            step = 1;
        } else if (step == 1 && seen.isSettled()) {
            for (const TerrainPlantGroup& group : listed.plantGroups) smaller = std::max(
                smaller,
                group.count > 0 ? group.room : 0u
            );
            addGround(game.scene(), oneTile(20, "test:second"));
            step = 2;
        } else if (step == 2 && holding == 2) {
            game.scene().destroyEntity(firstGround);
            step = 3;
        }
        return step == 3 && seen.isSettled();
    });
    REQUIRE(ran > 0);
    // The stroke moved the tile to a run of fewer slots.
    REQUIRE(smaller > 0u);
    REQUIRE(smaller < room);
    CHECK(listedCount(*seen.frame().terrain) > 0u);
    CHECK(drawnListed);
}

TEST("several terrains grow no more than MAX_PLANT_DRAWS together, each its share, never listing past twice it") {
    Game game;
    ResourceManager& resources = game.resources();
    // Terrains a whole number of which ask MAX_PLANT_DRAWS, together twice it: each grows half of every square's ask.
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    const size_t tiles = (vertices - 1) / TerrainSystem::PLANT_TILE * (
        (vertices - 1) / TerrainSystem::PLANT_TILE
    );
    const size_t squares  = TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE;
    const size_t terrains = 2 * TerrainPlants::MAX_PLANT_DRAWS / (tiles * tileAsk(tiles));
    const auto perSquare  = static_cast<float>(tileAsk(tiles) / squares);
    for (size_t t = 0; t < terrains; ++t) {
        TerrainAsset terrain = grassland(resources, vertices, perSquare, 255);
        addGround(game.scene(), resources.add(std::move(terrain), "test:field" + std::to_string(t)));
    }
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    bool underTwice = true;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        underTwice = underTwice && listedCount(*seen.frame().terrain) <= 2 * TerrainPlants::MAX_PLANT_DRAWS;
        return seen.isSettled();
    });
    REQUIRE(ran > 0);
    CHECK(underTwice);
    const TerrainFrame& listed = *seen.frame().terrain;
    CHECK(listedCount(listed) == TerrainPlants::MAX_PLANT_DRAWS);
    std::vector<size_t> each(listed.placements.size(), 0);
    for (const TerrainPlantGroup& group : listed.plantGroups) {
        if (group.count > 0) each[group.placement] += group.count;
    }
    CHECK(each == std::vector<size_t>(terrains, TerrainPlants::MAX_PLANT_DRAWS / terrains));
}

TEST("a terrain given another grid is counted at what it is still drawn with, so no other terrain's plants grow meanwhile") {
    Game game;
    ResourceManager& resources = game.resources();
    // Four which ask MAX_PLANT_DRAWS twice over together: the three others alone would grow more of their ask than the half each has.
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    const auto squares = static_cast<float>((vertices - 1) * (vertices - 1));
    const float ask = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS) / 2.0f / squares;
    std::vector<TerrainHandle> fields;
    for (int t = 0; t < 4; ++t) {
        fields.push_back(resources.add(grassland(resources, vertices, ask, 255), "test:field" + std::to_string(t)));
        addGround(game.scene(), fields.back());
    }
    TerrainWatch& seen = watchTerrains(game);
    std::vector<uint64_t> was;
    int  waited = 0;
    bool still  = true;
    REQUIRE(game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (was.empty()) {
            if (!seen.isSettled()) return false;
            was = revisionsOf(listed);
            REQUIRE(resources.edit(fields[0]).resample(8 * TerrainChunks::CELLS + 1));
            resources.commit(fields[0]);
            return false;
        }
        // The new grid shows.
        if (listed.chunks.size() != 4u * 2u * 2u) return true;
        still = still && revisionsOf(listed) == was;
        ++waited;
        return false;
    }) > 0);
    CHECK(waited > 0);
    CHECK(still);
}

TEST("a terrain given its first plant layer makes the plants' pages ahead of its plants, so a stroke once they are made lists its first plants in its frame, one asking all every terrain grows among them, and so does the next after they are all erased") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, 1 m squares, no layer; then one painted nowhere; then every tile at full density, past MAX_PLANT_DRAWS; then none; then every tile at a fifth.
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    const uint32_t tiles    = (vertices - 1) / TerrainSystem::PLANT_TILE;
    TerrainAsset terrain = grassland(resources, vertices, 20.0f, 0);
    const TerrainFoliage layer = terrain.foliage[0];
    terrain.foliage.clear();
    const TerrainHandle field = resources.add(std::move(terrain), "test:field");
    addGround(game.scene(), field);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    const std::vector<uint8_t> strokes = {255, 0, 51};
    bool layered = false;
    bool   struck  = false;           // A stroke landed the frame before.
    std::vector<size_t> first;        // What each stroke listed in its frame, and once settled.
    std::vector<size_t> last;
    std::vector<size_t> space;        // The space then.
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& at = *seen.frame().terrain;
        if (struck) {
            first.push_back(listedCount(at));
            space.push_back(at.plants.size());
        }
        struck = false;
        if (!seen.isSettled()) return false;
        if (!layered) {
            resources.edit(field).foliage = {layer};
            resources.commit(field);
            layered = true;
            return false;
        }
        if (!spaceMade(at)) return false;
        if (first.size() > last.size()) last.push_back(listedCount(at));
        if (last.size() == strokes.size()) return true;
        TerrainAsset& edited = resources.edit(field);
        for (uint32_t t = 0; t < tiles * tiles; ++t) paintTile(edited, t % tiles, t / tiles, strokes[last.size()]);
        resources.commit(field, everywhere(edited));
        struck = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(space == std::vector<size_t>(strokes.size(), TerrainPlantSpace::LENGTH));
    CHECK(first[0] > 0u);
    CHECK(last[0] >= TerrainPlants::MAX_PLANT_DRAWS / 2);
    CHECK(last[1] == 0u);
    CHECK(first[2] > 0u);
}

TEST("a terrain removed once the plants' pages are begun ahead of its first stroke leaves them made whole for another with a plant layer, and the last such removed gives them all back, the cull's columns too") {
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
    // The pages once the first has gone and they are made, and the frame after the last goes, the cull's columns too.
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
    CHECK(last >= TerrainPlantSpace::LENGTH);
    CHECK(left == 0u);
    CHECK(cull <= page);
}

TEST("a tile grown as its layer no longer scatters, asking nothing in the same stroke, lists none of the plants it held, and painted again grows its ask, however many times over") {
    Game game;
    ResourceManager& resources = game.resources();
    // A tile asking half of MAX_TILE_DRAWS; were the draws it held counted still, the times over would take every terrain past twice MAX_PLANT_DRAWS, and it would grow none.
    const float perSquareMeter = static_cast<float>(TerrainSystem::MAX_TILE_DRAWS) / 2.0f / 49.0f;
    TerrainAsset terrain = grassland(resources, 2 * TerrainChunks::CELLS + 1, perSquareMeter, 0);
    paintTile(terrain, 1, 1, 255);
    const size_t times = 8 * TerrainPlants::MAX_PLANT_DRAWS / TerrainSystem::MAX_TILE_DRAWS;
    const TerrainHandle field = resources.add(std::move(terrain), "test:field");
    addGround(game.scene(), field);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);

    size_t grown   = 0;
    size_t least   = std::numeric_limits<size_t>::max();
    size_t painted = 0;
    bool erased = false;
    bool held   = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        // Each stroke read once the terrain has made all the last asked.
        if (!seen.isSettled()) return false;
        const size_t listed = listedCount(*seen.frame().terrain);
        if (grown == 0) {
            grown = listed;
        } else if (erased) {
            held = held || listed != 0 || !drawnPlants(seen.frame()).empty();
        } else {
            least = std::min(least, listed);
            if (++painted == times) return true;
        }
        // Another seed and nothing painted in one stroke, then painted again in the next.
        TerrainAsset& edited = resources.edit(field);
        if (!erased) edited.foliage[0].seed += 1;
        paintTile(edited, 1, 1, erased ? 255 : 0);
        resources.commit(field);
        erased = !erased;
        return false;
    });
    REQUIRE(ran > 0);
    REQUIRE(grown * 4 > TerrainSystem::MAX_TILE_DRAWS);
    CHECK(!held);
    CHECK(least * 2 > grown);
}

TEST("a stroke on a terrain made whole makes again the chunk, the weight map or the plants it touched, and lists again nothing else") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, a meter between vertices: the first chunk lies where x and z are negative, the last where both are positive.
    const uint32_t vertices    = 2 * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = resources.add(grassland(resources, vertices, 1.0f, 0), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);

    // What a frame shows of what the terrain is made into: each chunk's finest mesh's version, the weight map's, where the plants stand and the runs they are listed in.
    struct Shown {
        std::vector<uint64_t>                      chunks;
        uint64_t                                   weights = 0;
        std::vector<glm::mat4>                     plants;
        std::vector<std::pair<uint32_t, uint64_t>> groups;  ///< Each holding plants: where its run begins, and its revision.
    };
    const auto inLast = [](const std::vector<glm::mat4>& plants) {
        std::vector<glm::mat4> in;
        for (const glm::mat4& plant : plants) {
            if (plant[3].x > 0.0f && plant[3].z > 0.0f) in.push_back(plant);
        }
        return in;
    };
    // A dab in the middle of the first chunk and one in the last's, clear of every other chunk's vertices.
    const float middle = 0.5f * static_cast<float>(TerrainChunks::CELLS);
    const TerrainBrush::Dab first = dabAt({-middle, -middle}, 6.0f);
    const TerrainBrush::Dab last  = dabAt({middle, middle}, 6.0f);
    std::vector<Shown> shown;
    game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& made = *seen.frame().terrain;
        if (!(seen.isSettled() && spaceMade(made))) return false;
        Shown now;
        for (const TerrainChunk& chunk : made.chunks) {
            now.chunks.push_back(resources.get(chunk.levels[0]).version());
        }
        now.weights = resources.get(resources.get(made.chunks[0].material).layerWeights).version();
        now.plants  = standing(listedPlants(made));
        for (const TerrainPlantGroup& group : made.plantGroups) {
            if (group.count > 0) now.groups.emplace_back(group.first, group.revision);
        }
        shown.push_back(now);

        // Whole, then a stroke each time it settles, each shown then, the last's changing nothing.
        if (shown.size() == 6) return true;
        TerrainAsset& edited = resources.edit(handle);
        if (shown.size() == 1) TerrainBrush::raise(edited, first, 2.0f);
        if (shown.size() == 2) TerrainBrush::paint(edited, last, 1);
        if (shown.size() == 3) TerrainBrush::grow(edited, last, 0, 1.0f);
        if (shown.size() == 4) TerrainBrush::grow(edited, first, 0, 1.0f);
        resources.commit(handle);
        return false;
    });
    REQUIRE(shown.size() == 6u);
    const Shown& whole   = shown[0];
    const Shown& raised  = shown[1];
    const Shown& painted = shown[2];
    const Shown& grown   = shown[3];
    const Shown& both    = shown[4];
    const Shown& same    = shown[5];
    REQUIRE(whole.chunks.size() == 4u);
    REQUIRE(raised.chunks.size() == 4u);

    // Heights raised in the first chunk: its meshes alone.
    CHECK(raised.chunks[0] != whole.chunks[0]);
    CHECK(std::equal(raised.chunks.begin() + 1, raised.chunks.end(), whole.chunks.begin() + 1));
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
    const auto keeps = [](const Shown& later, const Shown& earlier) {
        return std::all_of(earlier.groups.begin(), earlier.groups.end(), [&](const auto& group) {
            return std::find(later.groups.begin(), later.groups.end(), group) != later.groups.end();
        });
    };
    CHECK(both.plants.size() > grown.plants.size());
    CHECK(inLast(both.plants) == grown.plants);
    CHECK(keeps(both, grown));
    CHECK(both.chunks == grown.chunks);
    // A version moved over the same terrain: nothing is made or listed again.
    CHECK(same.chunks == both.chunks);
    CHECK(same.weights == both.weights);
    CHECK(same.plants == both.plants);
    CHECK(same.groups == both.groups);
}

TEST("a terrain given other materials and another tiling in play is drawn with them from the next frame, in the material its chunks have") {
    Game game;
    ResourceManager& resources = game.resources();
    const MaterialHandle sand = resources.add(MaterialAsset{}, "test:sand");
    const MaterialHandle rock = resources.add(MaterialAsset{}, "test:rock");
    TerrainAsset terrain = flat(TerrainChunks::CELLS + 1, 32.0f);
    terrain.layers[0] = sand;
    const TerrainHandle handle = resources.add(std::move(terrain), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    MaterialHandle drawn;
    REQUIRE(game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (drawn) return true;
        if (!seen.isSettled()) return false;
        drawn = listed.chunks.front().material;
        CHECK(resources.get(drawn).layers[0] == sand);
        TerrainAsset& edited = resources.edit(handle);
        edited.layers[0]      = rock;
        edited.layerTiling[0] = 8.0f;
        // No vertex holds anything else.
        resources.commit(handle, GridRegion{});
        return false;
    }) > 0);
    REQUIRE(seen.frame().terrain->chunks.size() == 1u);
    CHECK(seen.frame().terrain->chunks.front().material == drawn);
    CHECK(resources.get(drawn).layers[0] == rock);
    CHECK(resources.get(drawn).layerTiling[0] == glm::vec2(4.0f));
}

TEST("a plant's coarser level taken away is drawn no more, though another mesh comes the same frame, and one made later is drawn") {
    Game game;
    ResourceManager& resources = game.resources();
    const std::string named = LOD::levelName("test:tuft", 1);
    TerrainAsset terrain = grassland(resources, 33, 0.25f, 255);
    const MeshHandle level = resources.add(engineShape(EngineShapes::CUBE), named);
    addGround(game.scene(), resources.add(std::move(terrain), "test:meadow"));
    TerrainWatch& seen = watchTerrains(game);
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
        if (drawn.size() == 2) made = resources.add(engineShape(EngineShapes::CUBE), named);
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

TEST("what a commit says a terrain's edit changed is all it reads again: its chunks, weights and plants there alone, nothing for an empty region, and everywhere for a commit that says nothing") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, 1 m squares, a layer of plants painted nowhere.
    const uint32_t vertices    = 2 * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = resources.add(grassland(resources, vertices, 0.05f, 0), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);

    // Each time it settles: each chunk's finest mesh's version, the weight map, what it says its last commit changed, its texels, and the plants listed.
    struct Shown {
        std::vector<uint64_t> chunks;
        uint64_t              weights = 0;
        bool                  region  = false;  // Its last commit said where.
        GridRegion            changed;
        bool                  texels  = false;  // Its texels are the terrain's weights.
        size_t                plants  = 0;
    };
    const float middle = 0.5f * static_cast<float>(TerrainChunks::CELLS);
    const TerrainBrush::Dab last = dabAt({middle, middle}, 6.0f);
    std::vector<Shown> shown;
    GridRegion painted;
    uint64_t mapWas = 0;
    game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& at = *seen.frame().terrain;
        if (!(seen.isSettled() && spaceMade(at))) return false;
        Shown now;
        for (const TerrainChunk& chunk : at.chunks) now.chunks.push_back(resources.get(chunk.levels[0]).version());
        const TextureAsset& map = resources.get(resources.get(at.chunks[0].material).layerWeights);
        const auto said = map.changedSince(mapWas);
        now.weights = map.version();
        now.region  = said.has_value();
        if (said && !said->empty()) now.changed = said->front();
        now.texels = map.pixelData == resources.get(handle).weights;
        mapWas     = map.version();
        now.plants = listedCount(at);
        shown.push_back(now);

        // Whole, then an edit each time it settles, each shown then.
        if (shown.size() == 5) return true;
        TerrainAsset& edited = resources.edit(handle);
        if (shown.size() == 1) {
            // Heights moved in the first chunk unsaid, and plants grown in the last, said: only the last's are read.
            edited.heights[vertex(edited, 5, 5)] = 3.0f;
            edited.foliage[0].density.assign(edited.foliage[0].density.size(), 255);
            resources.commit(handle, TerrainBrush::grow(edited, last, 0, 1.0f));
        }
        if (shown.size() == 2) resources.commit(handle, GridRegion{});
        if (shown.size() == 3) resources.commit(handle);
        if (shown.size() == 4) {
            painted = TerrainBrush::paint(edited, last, 2);
            resources.commit(handle, painted);
        }
        return false;
    });
    REQUIRE(shown.size() == 5u);
    const Shown& whole  = shown[0];
    const Shown& said   = shown[1];
    const Shown& empty  = shown[2];
    const Shown& unsaid = shown[3];
    const Shown& paint  = shown[4];
    REQUIRE(whole.chunks.size() == 4u);

    // The plants it said grew in the last chunk; the heights it did not left the first as it was.
    CHECK(whole.plants == 0u);
    CHECK(said.plants > 0u);
    CHECK(said.chunks == whole.chunks);
    // Nothing said, nothing read.
    CHECK(empty.chunks == said.chunks);
    CHECK(empty.plants == said.plants);
    // A commit that says nothing reads it all: the first chunk, and every tile's density.
    CHECK(unsaid.chunks[0] != empty.chunks[0]);
    CHECK(std::equal(unsaid.chunks.begin() + 1, unsaid.chunks.end(), empty.chunks.begin() + 1));
    CHECK(unsaid.plants > said.plants);
    CHECK(unsaid.weights == empty.weights);
    // A layer painted: the map's texels there alone, said as its chunk's own.
    const auto n = static_cast<int>(TerrainChunks::CELLS);
    REQUIRE(painted.i0 >= n);
    CHECK(paint.weights != unsaid.weights);
    CHECK(paint.region);
    CHECK(paint.changed.i0 == n);
    CHECK(paint.changed.j0 == n);
    CHECK(paint.texels);
    CHECK(paint.chunks == unsaid.chunks);
}

TEST("strokes of one frame, each its own commit, are each read where it lay and nothing between them: their chunks made again and their weights said apart") {
    Game game;
    ResourceManager& resources = game.resources();
    // Four chunks a side, 1 m squares: a stroke inside the first chunk and one inside the last.
    const uint32_t vertices = 4 * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = resources.add(flat(vertices, static_cast<float>(vertices - 1)), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    const auto versions = [&] {
        std::vector<uint64_t> now;
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) now.push_back(resources.get(chunk.levels[0]).version());
        return now;
    };
    const auto map = [&]() -> const TextureAsset& {
        return resources.get(resources.get(seen.frame().terrain->chunks[0].material).layerWeights);
    };
    const float middle = 1.5f * static_cast<float>(TerrainChunks::CELLS);
    const auto stroke = [&](float at) {
        TerrainAsset& edited = resources.edit(handle);
        GridRegion touched   = TerrainBrush::raise(edited, dabAt({at, at}, 6.0f), 1.0f);
        touched.add(TerrainBrush::paint(edited, dabAt({at, at}, 6.0f), 2));
        resources.commit(handle, touched);
    };

    const size_t last = 4 * 4 - 1;
    std::vector<uint64_t> before;
    std::vector<uint64_t> after;
    std::optional<std::vector<GridRegion>> said;
    uint64_t mapWas = 0;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (before.empty()) {
            if (!seen.isSettled()) return false;
            before = versions();
            mapWas = map().version();
            // A height moved between the two that neither says.
            TerrainAsset& edited = resources.edit(handle);
            edited.heights[vertex(edited, static_cast<int>(vertices) / 2, static_cast<int>(vertices) / 2)] = 3.0f;
            stroke(-middle);
            stroke(middle);
            return false;
        }
        after = versions();
        said  = map().changedSince(mapWas);
        return seen.isSettled();
    });
    REQUIRE(ran > 0);
    CHECK(after[0] != before[0]);
    CHECK(after[last] != before[last]);
    for (size_t c = 1; c < last; ++c) CHECK(after[c] == before[c]);
    // The map's texels of the first chunk and of the last, each alone.
    const auto n = static_cast<int>(TerrainChunks::CELLS);
    REQUIRE(said);
    CHECK(said->size() == 2u);
    for (const GridRegion& region : *said) CHECK((region.i1 < n || region.i0 >= 3 * n));
    CHECK(map().pixelData == resources.get(handle).weights);
}

TEST("of strokes that meet in a frame, each its own commit, the chunk under the center of the newest is made in that frame, not the one between them") {
    Game game;
    ResourceManager& resources = game.resources();
    // Eight chunks a side, 1 m squares: two strokes side by side, wide enough to be read as one.
    const uint32_t vertices = 8 * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = resources.add(flat(vertices, static_cast<float>(vertices - 1)), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    const auto newest = [&] {
        return resources.get(seen.frame().terrain->chunks[4 * 8 + 5].levels[0]).version();
    };
    uint64_t before = 0;
    uint64_t after  = 0;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (before != 0) {
            after = newest();
            return true;
        }
        if (!seen.isSettled()) return false;
        before = newest();
        const uint64_t struck = resources.get(handle).version();
        // The last's center lies in the sixth chunk of the fifth row, the middle of the two in the one before it.
        for (const float x : {-40.0f, 40.0f}) {
            TerrainAsset& edited = resources.edit(handle);
            resources.commit(handle, TerrainBrush::raise(edited, dabAt({x, 1.0f}, 60.0f), 1.0f));
        }
        const auto said = resources.get(handle).changedSince(struck);
        REQUIRE(said);
        REQUIRE(said->size() == 1u);
        REQUIRE((said->front().i0 + said->front().i1) / 2 / static_cast<int>(TerrainChunks::CELLS) == 4);
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(after != before);
}

TEST("a commit makes again every chunk whose normals read a height it changed, though none of the chunk's own vertices moved, and no chunk past them") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side: the first column's vertices end at CELLS, whose normals read the column after it.
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = resources.add(flat(vertices, static_cast<float>(vertices - 1)), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);

    const auto raiseColumn = [&](int i) {
        TerrainAsset& edited = resources.edit(handle);
        for (int j = 0; j < static_cast<int>(vertices); ++j) edited.heights[vertex(edited, i, j)] += 1.0f;
        resources.commit(handle, GridRegion{i, 0, i, static_cast<int>(vertices) - 1});
    };
    const int next  = static_cast<int>(TerrainChunks::CELLS) + 1;  // One past the first column's last vertex: its normals read it.
    const int clear = next + 1;                                      // Two past: no normal of the first column reads it.
    // Settled, then each column raised, each time it settles again.
    std::vector<std::vector<uint64_t>> versions;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        versions.emplace_back();
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) {
            versions.back().push_back(resources.get(chunk.levels[0]).version());
        }
        if (versions.size() == 1) raiseColumn(next);
        if (versions.size() == 2) raiseColumn(clear);
        return versions.size() == 3;
    });
    REQUIRE(ran > 0);

    // Chunks run along x first: 0 and 2 the first column, 1 and 3 the second.
    for (const std::vector<uint64_t>& made : versions) REQUIRE(made.size() == 4);
    for (size_t c = 0; c < 4; ++c) CHECK(versions[1][c] != versions[0][c]);
    CHECK(versions[2][0] == versions[1][0]);
    CHECK(versions[2][2] == versions[1][2]);
    CHECK(versions[2][1] != versions[1][1]);
    CHECK(versions[2][3] != versions[1][3]);
}

TEST("a commit that says nothing of where reads a terrain's chunks again, and finds every one it moved") {
    Game game;
    ResourceManager& resources = game.resources();
    // Eight chunks a side and every plant layer, none growing: a chunk read again reads each layer's density.
    const uint32_t vertices = 8 * TerrainChunks::CELLS + 1;
    TerrainAsset terrain    = flat(vertices, 80.0f);
    TerrainFoliage layer;
    layer.density.assign(static_cast<size_t>(vertices) * vertices, 0);
    terrain.foliage.assign(TerrainAsset::MAX_FOLIAGE, layer);
    const TerrainHandle handle = resources.add(std::move(terrain), "test:wide");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    const auto versions = [&] {
        std::vector<uint64_t> now;
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) now.push_back(resources.get(chunk.levels[0]).version());
        return now;
    };
    // The weight map's vertices that hold the second layer.
    const size_t per = TerrainAsset::WEIGHTS_PER_VERTEX;
    const auto moved = [&] {
        const TerrainFrame& made = *seen.frame().terrain;
        const std::vector<uint8_t>& texels = resources.get(resources.get(made.chunks[0].material).layerWeights).pixelData;
        size_t count = 0;
        for (size_t v = 0; v * per < texels.size(); ++v) count += texels[v * per + 1] == 255 ? 1 : 0;
        return count;
    };
    std::vector<uint64_t> before;
    size_t taken = 0;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (before.empty()) {
            if (!seen.isSettled()) return false;
            // Every height raised and every weight moved to the second layer, unsaid.
            before = versions();
            TerrainAsset& edited = resources.edit(handle);
            for (float& height : edited.heights) height += 1.0f;
            for (size_t v = 0; v < edited.heights.size(); ++v) {
                edited.weights[v * per]     = 0;
                edited.weights[v * per + 1] = 255;
            }
            resources.commit(handle);
            return false;
        }
        const std::vector<uint64_t> now = versions();
        bool every = true;
        for (size_t c = 0; c < now.size(); ++c) every = every && now[c] != before[c];
        taken = moved();
        return every && seen.isSettled();
    });
    REQUIRE(ran > 0);
    REQUIRE(before.size() == 64u);
    CHECK(taken == static_cast<size_t>(vertices) * vertices);
}

TEST("a stroke whose commit has every tile grown again for its layer draws each chunk's plants on its ground in every frame: a chunk still to be made keeps the plants it has") {
    Game game;
    ResourceManager& resources = game.resources();
    // Eight chunks a side, 1 m squares, plants everywhere; a raise moving most of its chunks.
    const uint32_t vertices = 8 * TerrainChunks::CELLS + 1;
    const auto chunk = static_cast<float>(TerrainChunks::CELLS);
    const TerrainHandle handle = resources.add(grassland(resources, vertices, 0.2f, 255), "test:meadow");
    addGround(game.scene(), handle);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);
    bool dabbed = false;
    bool waited = false;   // A frame drew plants on ground the stroke had not raised yet.
    bool bare   = false;   // A frame drew a chunk without plants.
    float off = 0.0f;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (dabbed) {
            const TerrainFrame& frame = *seen.frame().terrain;
            std::set<std::pair<float, float>> planted;
            for (const TerrainPlantDraw& plant : listedPlants(frame)) {
                const glm::vec3 at(plant.model[3]);
                planted.emplace(std::floor(at.x / chunk), std::floor(at.z / chunk));
                waited = waited || at.y < ON_GROUND;
            }
            bare = bare || planted.size() < frame.chunks.size();
            off  = std::max(off, offGround(resources, frame));
            return seen.isSettled();
        }
        if (!seen.isSettled()) return false;
        TerrainAsset& edited = resources.edit(handle);
        edited.foliage[0].seed = 7;
        resources.commit(handle, TerrainBrush::raise(edited, dabAt({0.0f, 0.0f}, 200.0f, 1.0f), 2.0f));
        dabbed = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(waited);
    CHECK(!bare);
    CHECK(off < ON_GROUND);
}

TEST("a stroke landing before the plants' pages are made lists its plants once they are made") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, every tile painted within itself the frame the terrain arrives in, a page of the space made by then at the most.
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    const uint32_t tiles    = (vertices - 1) / TerrainSystem::PLANT_TILE;
    const TerrainHandle field = resources.add(grassland(resources, vertices, 8.0f, 0), "test:field");
    addGround(game.scene(), field);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);
    bool stroked = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        if (!stroked) {
            REQUIRE(listed.plants.capacity() < TerrainPlantSpace::LENGTH);
            TerrainAsset& edited = resources.edit(field);
            for (uint32_t t = 0; t < tiles * tiles; ++t) paintTile(edited, t % tiles, t / tiles, 255);
            resources.commit(field, everywhere(edited));
            stroked = true;
            return false;
        }
        return seen.isSettled();
    });
    REQUIRE(ran > 0);
    CHECK(listedCount(*seen.frame().terrain) == size_t{tiles} * tiles * 49 * 8);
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

TEST("publishing what a task grew counts each plant it lists, so the frame's work does not take a dense chunk's to cost what a bare one's does") {
    World world;
    // One chunk, a plant a square, whose tiles one task grows.
    const uint32_t squares = TerrainChunks::CELLS;
    TerrainAsset field     = grassland(world.resources, squares + 1, 1.0f, 255);
    addGround(world.scene, world.resources.add(std::move(field), "test:field"));
    settleWithNoTime(world, true, [](const TerrainFrame&) {});
    // Each turn ran one piece, so the most units of a turn are a piece's.
    uint64_t units = 0;
    for (const FrameWork::Report& report : world.work.report()) {
        if (std::string(report.name) == "TerrainSystem/Tiles") units = report.worst.units;
    }
    CHECK(units > uint64_t{squares} * squares);
}

TEST("terrains whose tiles are owed list them in turn, and so do terrains whose chunks are: neither has all its plants listed again before the other's first") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two of two chunks a side, a plant a square; and a lawn of one chunk, bare until it is painted to ask what every terrain may draw, which thins every square of the other two: their tiles are owed then, not their chunks.
    const uint32_t cells    = TerrainChunks::CELLS;
    const uint32_t vertices = 2 * cells + 1;
    const float    densest  = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS) / static_cast<float>(cells * cells);
    std::vector<TerrainHandle> fields;
    std::vector<EntityId>      grounds;
    for (const char* name : {"test:one", "test:other"}) {
        fields.push_back(resources.add(grassland(resources, vertices, 1.0f, 255), name));
        grounds.push_back(addGround(game.scene(), fields.back()));
    }
    const TerrainHandle lawn = resources.add(grassland(resources, cells + 1, densest, 0), "test:lawn");
    addGround(game.scene(), lawn);
    TerrainWatch& seen = watchTerrains(game);

    // Whether the two terrains' groups listed past revision @p since interleave: each has one listed before the other's last. Both have some.
    const auto interleaved = [&](uint64_t since) {
        const TerrainFrame& frame = *seen.frame().terrain;
        std::vector<uint64_t> first(2, std::numeric_limits<uint64_t>::max());
        std::vector<uint64_t> last(2, 0);
        for (const TerrainPlantGroup& group : frame.plantGroups) {
            if (group.count == 0 || group.revision <= since) continue;
            for (size_t t = 0; t < 2; ++t) {
                if (!(frame.placements[group.placement].entity == grounds[t])) continue;
                first[t] = std::min(first[t], group.revision);
                last[t]  = std::max(last[t], group.revision);
            }
        }
        return last[0] > 0 && last[1] > 0 && first[0] < last[1] && first[1] < last[0];
    };
    const auto newest = [&] {
        uint64_t revision = 0;
        for (const TerrainPlantGroup& group : seen.frame().terrain->plantGroups) revision = std::max(revision, group.revision);
        return revision;
    };

    enum class Owed { Nothing, Chunks, Tiles };
    Owed owed = Owed::Nothing;
    uint64_t since = 0;
    bool chunksTurn = false;
    bool tilesTurn  = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        switch (owed) {
            case Owed::Nothing: {
                // Another seed for both, said nowhere: every chunk of each is owed, its tiles with it.
                for (const TerrainHandle field : fields) {
                    resources.edit(field).foliage[0].seed += 1;
                    resources.commit(field);
                }
                owed = Owed::Chunks;
                break;
            }
            case Owed::Chunks: {
                chunksTurn = interleaved(since);
                TerrainAsset& edited = resources.edit(lawn);
                std::fill(edited.foliage[0].density.begin(), edited.foliage[0].density.end(), uint8_t{255});
                resources.commit(lawn, everywhere(edited));
                owed = Owed::Tiles;
                break;
            }
            case Owed::Tiles: {
                tilesTurn = interleaved(since);
                return true;
            }
        }
        since = newest();
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(chunksTurn);
    CHECK(tilesTurn);
}
