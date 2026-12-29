// Terrains edited at random - strokes said and unsaid, regrids, layers, entities and worlds coming and going - settle as a load of them would leave them, by seed.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "base/fnv1a.h"
#include "core/frame/terrain_frame.h"
#include "core/frame_work.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/scene/hidden.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_system.h"
#include "system/terrain/terrain_brush.h"
#include "system/terrain/terrain_chunks.h"
#include "system/terrain/terrain_plants.h"
#include "system/terrain/terrain_system.h"
#include "system/terrain/terrain_window.h"

#include "harness/check.h"
#include "harness/fields.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/workers.h"
#include "harness/world.h"

using namespace Vkm::Engine;
using namespace Vkm::Test;

namespace {

constexpr size_t   TERRAINS      = 3;                   ///< The assets, and the entities, which any of them may stand on.
constexpr uint32_t RESOLUTIONS[] = {33, 65, 129, 257};  ///< A chunk to 64.
constexpr int      EDITS         = 160;                 ///< The frames one may edit in.
constexpr uint32_t SEEDS         = 20;

using Dice = std::mt19937;

// The standard fixes what the engine gives, not what its distributions do.
uint32_t pick(Dice& dice, uint32_t n) { return static_cast<uint32_t>(dice() % n); }

// Each game adds them first, so their handles are the same in every one.
TerrainPlantPart tuft(ResourceManager& resources, uint32_t which) {
    const std::string name = "test:tuft" + std::to_string(which);
    const MeshHandle     mesh  = resources.findOrAdd<MeshAsset>(name, [] { return engineShape(EngineShapes::CUBE); });
    const MaterialHandle green = resources.findOrAdd<MaterialAsset>("test:green", [] { return MaterialAsset{}; });
    return {mesh, green, glm::mat4(1.0f)};
}

// @p dense, one all the terrains' ask at which is thinned.
TerrainFoliage layerOf(ResourceManager& resources, Dice& dice, const TerrainAsset& terrain, bool dense) {
    TerrainFoliage layer;
    layer.parts.push_back(tuft(resources, pick(dice, 3)));
    layer.density.assign(terrain.vertexCount(), static_cast<uint8_t>(pick(dice, 2) * 255));
    layer.perSquareMeter = dense ? 3.0f : 0.1f;
    layer.maxDistance    = 1000.0f;
    layer.seed           = pick(dice, 1000);
    return layer;
}

GridRegion stroke(TerrainAsset& terrain, Dice& dice) {
    if (!terrain.hasValidGrid()) return {};
    const float half = 0.5f * terrain.size;
    const auto  across = [&] { return static_cast<float>(pick(dice, 1001)) / 1000.0f * terrain.size - half; };
    const float x = across();
    const float z = across();
    const TerrainBrush::Dab dab = dabAt({x, z}, 1.0f + static_cast<float>(pick(dice, static_cast<uint32_t>(half))));
    switch (pick(dice, 5)) {
        case 0: return TerrainBrush::smooth(terrain, dab);
        case 1: return TerrainBrush::paint(terrain, dab, pick(dice, TerrainAsset::WEIGHTS_PER_VERTEX));
        case 2:
            if (!terrain.foliage.empty()) {
                const uint32_t layer = pick(dice, static_cast<uint32_t>(terrain.foliage.size()));
                return TerrainBrush::grow(terrain, dab, layer, pick(dice, 3) == 0 ? 0.0f : 1.0f);
            }
            [[fallthrough]];
        default: return TerrainBrush::raise(terrain, dab, 1.0f + static_cast<float>(pick(dice, 5)));
    }
}

struct Fields {
    std::vector<MeshAsset>             tufts;   ///< The plants' meshes, by tuft(), as the edits left them.
    std::vector<TerrainAsset>          assets;
    std::vector<std::optional<size_t>> stands;  ///< By entity, the asset it draws, or none.
};

struct Shown {
    struct Ground {
        std::vector<uint64_t> chunks;   ///< A key of every level of each, as its mesh holds it.
        std::vector<uint8_t>  weights;  ///< The map's texels.
        std::vector<uint64_t> plants;   ///< A key of each, sorted, as a run holds them in the order they came: where it stands, its mesh, its box and its reach.
    };

    std::vector<Ground> grounds;        ///< By entity.
    size_t              meshes    = 0;  ///< The assets the world holds, what the terrains are made into among them.
    size_t              textures  = 0;
    size_t              materials = 0;
};

uint64_t meshKey(const MeshAsset& mesh) {
    uint64_t key = fnv1a64Bytes(mesh.indices.data(), mesh.indices.size() * sizeof(mesh.indices[0]));
    for (const Vertex& vertex : mesh.vertices) {
        key = fnv1a64Bytes(&vertex.position, sizeof(vertex.position), key);
        key = fnv1a64Bytes(&vertex.normal, sizeof(vertex.normal), key);
    }
    return key;
}

uint64_t plantKey(const TerrainPlantDraw& plant) {
    const uint32_t slot = plant.mesh.id();
    uint64_t key = fnv1a64Bytes(&plant.model, sizeof(plant.model));
    key = fnv1a64Bytes(&slot, sizeof(slot), key);
    key = fnv1a64Bytes(&plant.bounds.min, sizeof(plant.bounds.min), key);
    key = fnv1a64Bytes(&plant.bounds.max, sizeof(plant.bounds.max), key);
    return fnv1a64Bytes(&plant.maxDistance, sizeof(plant.maxDistance), key);
}

Shown shownOf(Game& game, const TerrainFrame& frame, const std::vector<EntityId>& entities) {
    const ResourceManager& resources = game.resources();
    Shown shown;
    for (const EntityId entity : entities) {
        Shown::Ground ground;
        for (const TerrainChunk& chunk : frame.chunks) {
            if (!(chunk.entity == entity)) continue;
            uint64_t key = FNV1A_OFFSET_BASIS;
            for (const MeshHandle& level : chunk.levels) {
                const uint64_t mesh = meshKey(resources.get(level));
                key = fnv1a64Bytes(&mesh, sizeof(mesh), key);
            }
            ground.chunks.push_back(key);
            ground.weights = resources.get(resources.get(chunk.material).layerWeights).pixelData;
        }
        for (const TerrainPlantGroup& group : frame.plantGroups) {
            if (group.count == 0 || !(frame.placements[group.placement].entity == entity)) continue;
            for (uint32_t p = group.first; p < group.first + group.count; ++p) ground.plants.push_back(plantKey(frame.plants[p]));
        }
        std::sort(ground.plants.begin(), ground.plants.end());
        shown.grounds.push_back(std::move(ground));
    }
    shown.meshes    = resources.countOfType<MeshAsset>();
    shown.textures  = resources.countOfType<TextureAsset>();
    shown.materials = resources.countOfType<MaterialAsset>();
    return shown;
}

EntityId stand(Scene& scene, size_t at, std::optional<TerrainHandle> terrain) {
    const EntityId entity = scene.createEntity();
    Transform pose;
    pose.position.x = 300.0f * static_cast<float>(at);
    scene.add(entity, pose);
    if (terrain) scene.add(entity, Terrain{*terrain, true});
    return entity;
}

Shown loaded(const Fields& fields) {
    Game game;
    for (uint32_t which = 0; which < 3; ++which) {
        const MeshHandle mesh = tuft(game.resources(), which).mesh;
        MeshAsset& cube = game.resources().edit(mesh);
        cube.vertices = fields.tufts[which].vertices;
        cube.computeAndSetBounds();
        game.resources().commit(mesh);
    }
    std::vector<TerrainHandle> handles;
    for (const TerrainAsset& asset : fields.assets) handles.push_back(game.resources().add(TerrainAsset(asset)));
    std::vector<EntityId> entities;
    for (size_t e = 0; e < fields.stands.size(); ++e) {
        const std::optional<size_t> on = fields.stands[e];
        entities.push_back(stand(game.scene(), e, on ? std::optional(handles[*on]) : std::nullopt));
    }
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);
    REQUIRE(game.runUntil(FRAMES_AT_MOST, [&](int) { return seen.isSettled(); }, 0) > 0);
    return shownOf(game, *seen.frame().terrain, entities);
}

Shown edited(uint32_t seed, Fields& fields) {
    Dice dice(seed);
    // Every other seed in a world standing still, as the editor's does, and half of those asks past what every terrain's plants may draw.
    const int  steps = seed % 2 == 0 ? 0 : 1;
    const bool dense = seed % 4 < 2;
    Game game;
    ResourceManager& resources = game.resources();
    Scene& scene = game.scene();
    auto owned = std::make_unique<Uploader>();
    Uploader& uploader = *owned;
    uploader.take(true, true);
    game.systems().render.setBackend(std::move(owned), game.engine().window());

    for (uint32_t which = 0; which < 3; ++which) tuft(resources, which);
    std::vector<TerrainHandle> handles;
    for (size_t t = 0; t < TERRAINS; ++t) {
        const uint32_t resolution = RESOLUTIONS[pick(dice, 4)];
        TerrainAsset terrain = flat(resolution, static_cast<float>(resolution - 1));
        if (pick(dice, 3) != 0) terrain.foliage.push_back(layerOf(resources, dice, terrain, dense));
        handles.push_back(resources.add(std::move(terrain), "test:field" + std::to_string(t)));
    }
    std::vector<EntityId> entities;
    for (size_t e = 0; e < TERRAINS; ++e) entities.push_back(stand(scene, e, handles[pick(dice, TERRAINS)]));
    addEye(scene);
    TerrainWatch& seen = watchTerrains(game);

    const auto edit = [&] {
        const TerrainHandle handle = handles[pick(dice, TERRAINS)];
        const size_t at = pick(dice, TERRAINS);
        EntityId& entity = entities[at];
        TerrainAsset& asset = resources.edit(handle);
        switch (pick(dice, 17)) {
            case 0: case 1: case 2: case 3: resources.commit(handle, stroke(asset, dice)); break;
            case 4: {
                // Two in a frame, each said alone.
                resources.commit(handle, stroke(asset, dice));
                resources.commit(handle, stroke(asset, dice));
                break;
            }
            case 5: stroke(asset, dice); resources.commit(handle); break;
            case 6: if (asset.resample(RESOLUTIONS[pick(dice, 4)])) resources.commit(handle); break;
            case 7: {
                if (asset.foliage.size() == 3) break;
                const auto before = asset.foliage.begin() + pick(dice, static_cast<uint32_t>(asset.foliage.size()) + 1);
                asset.foliage.insert(before, layerOf(resources, dice, asset, dense));
                resources.commit(handle);
                break;
            }
            case 8: {
                if (asset.foliage.empty()) break;
                asset.foliage.erase(asset.foliage.begin() + pick(dice, static_cast<uint32_t>(asset.foliage.size())));
                // No vertex holds anything else, which its commit may say.
                if (pick(dice, 2) == 0) resources.commit(handle);
                else resources.commit(handle, GridRegion{});
                break;
            }
            case 9: {
                if (asset.foliage.empty()) break;
                TerrainFoliage& layer = asset.foliage[pick(dice, static_cast<uint32_t>(asset.foliage.size()))];
                if (pick(dice, 2) == 0) layer.seed = pick(dice, 1000);
                else if (pick(dice, 2) == 0) layer.parts.push_back(tuft(resources, pick(dice, 3)));
                else layer.perSquareMeter *= pick(dice, 2) == 0 ? 2.0f : 0.5f;
                resources.commit(handle);
                break;
            }
            case 10: {
                if (scene.has<Hidden>(entity)) scene.remove<Hidden>(entity);
                else scene.add(entity, Hidden{});
                break;
            }
            case 11: {
                // Gone, and another in its slot the same frame.
                scene.destroyEntity(entity);
                entity = stand(scene, at, pick(dice, 3) == 0 ? std::nullopt : std::optional(handle));
                break;
            }
            case 12: {
                if (!scene.has<Terrain>(entity)) scene.add(entity, Terrain{handle, true});
                else if (pick(dice, 3) == 0) scene.remove<Terrain>(entity);
                else scene.get<Terrain>(entity).terrain = handle;
                break;
            }
            case 13: {
                const bool meshes = pick(dice, 2) == 0;
                uploader.take(meshes, pick(dice, 2) == 0);
                break;
            }
            case 14: {
                // A grid no terrain has, for a commit, then its own again.
                if (!asset.hasValidGrid()) break;
                const uint32_t own = asset.resolution;
                asset.resolution = 40;
                resources.commit(handle);
                asset.resolution = own;
                if (pick(dice, 2) == 0) resources.commit(handle);
                else resources.commit(handle, GridRegion{});
                break;
            }
            case 15: {
                // Two layers in each other's place: no vertex holds anything else.
                if (asset.foliage.size() < 2) break;
                std::swap(asset.foliage.front(), asset.foliage.back());
                resources.commit(handle, GridRegion{});
                break;
            }
            case 16: {
                // A plant's mesh in place, which every layer it draws is read again for, no terrain committed.
                const MeshHandle mesh = tuft(resources, pick(dice, 3)).mesh;
                MeshAsset& cube = resources.edit(mesh);
                for (Vertex& vertex : cube.vertices) vertex.position *= 1.1f;
                cube.computeAndSetBounds();
                resources.commit(mesh);
                break;
            }
            default: break;
        }
    };

    // While it is edited the tasks run here, between frames: how long each is out is the dice's.
    std::optional<HeldWorkers> held(std::in_place);
    bool  alive = true;
    float off   = 0.0f;
    const int ran = game.runUntil(EDITS + FRAMES_AT_MOST, [&](int frame) {
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) {
            alive = alive && scene.isAlive(chunk.entity) && resources.isAlive(chunk.material)
                && resources.isAlive(resources.get(chunk.material).layerWeights);
            for (const MeshHandle& level : chunk.levels) alive = alive && resources.isAlive(level);
        }
        if (alive) off = std::max(off, offGround(resources, *seen.frame().terrain));
        if (frame <= EDITS) {
            for (uint32_t run = pick(dice, 4); run > 1; --run) Vkm::Platform::runQueued();
            if (pick(dice, 3) > 0) edit();
            if (pick(dice, 4) == 0) edit();
            return false;
        }
        if (frame == EDITS + 1) {
            held.reset();
            uploader.take(true, true);
            for (const EntityId entity : entities) {
                if (scene.has<Hidden>(entity)) scene.remove<Hidden>(entity);
            }
            return false;
        }
        return seen.isSettled() && drawnPlants(seen.frame()) == listedSlots(*seen.frame().terrain);
    }, steps);
    // Nothing a frame lists is gone, its plants stand on the ground it draws, and once the edits stop everything owed is paid.
    CHECK(alive);
    CHECK(off < ON_GROUND);
    CHECK(ran > 0);

    for (uint32_t which = 0; which < 3; ++which) fields.tufts.emplace_back(resources.get(tuft(resources, which).mesh));
    for (const TerrainHandle handle : handles) fields.assets.emplace_back(resources.get(handle));
    for (const EntityId entity : entities) {
        const Terrain* terrain = scene.tryGet<Terrain>(entity);
        fields.stands.push_back(terrain ? std::optional<size_t>(std::find(handles.begin(), handles.end(), terrain->terrain) - handles.begin()) : std::nullopt);
    }
    return shownOf(game, *seen.frame().terrain, entities);
}

void checkSame(uint32_t seed, const Shown& shown, const Shown& load) {
    REQUIRE(shown.grounds.size() == load.grounds.size());
    for (size_t e = 0; e < load.grounds.size(); ++e) {
        const Shown::Ground& was = load.grounds[e];
        const Shown::Ground& is  = shown.grounds[e];
        const bool same = is.chunks == was.chunks && is.weights == was.weights && is.plants == was.plants;
        if (!same) {
            std::printf(
                "seed %u, terrain %zu of a load's: chunks %s, weights %s, plants %zu of %zu\n",
                seed,
                e,
                is.chunks == was.chunks ? "the same" : "other",
                is.weights == was.weights ? "the same" : "other",
                is.plants.size(),
                was.plants.size()
            );
        }
        CHECK(is.chunks == was.chunks);
        CHECK(is.weights == was.weights);
        CHECK(is.plants == was.plants);
    }
    CHECK(shown.meshes == load.meshes);
    CHECK(shown.textures == load.textures);
    CHECK(shown.materials == load.materials);
}

std::vector<glm::mat4> grownOn(const TerrainWindow& window, const GridRegion& on) {
    std::vector<TerrainPlants::Plant> grown;
    TerrainPlants::grow(window, 1.0f, on.i0, on.i1, on.j0, on.j1, grown);
    std::vector<TerrainPlantDraw> plants(grown.size());
    for (size_t p = 0; p < grown.size(); ++p) plants[p].model = grown[p].local;
    return standing(plants);
}

void checkStrokesHoldNothingBack(int steps) {
    Game game;
    ResourceManager& resources = game.resources();
    // One chunk whose plants are all every terrain may draw, so the one under a dab is the dearest a frame makes at once; bare chunks, each made at once under its dab; eight chunks a side, all raised by one dab; and one of plants, which arrives as the strokes begin. None has a collider, whose triangles would be built on the held workers.
    const uint32_t cells = TerrainChunks::CELLS;
    const float densest = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS) / static_cast<float>(cells * cells);
    const size_t bare = 8;
    const TerrainHandle lawn = resources.add(grassland(resources, cells + 1, densest, 255), "test:lawn");
    const TerrainHandle hills = resources.add(flat(8 * cells + 1, static_cast<float>(8 * cells)), "test:hills");
    const EntityId lawnGround  = stand(game.scene(), 0, lawn);
    const EntityId hillsGround = stand(game.scene(), 1, hills);
    std::vector<std::pair<TerrainHandle, float>> dabbed = {{lawn, 8.0f}, {hills, 400.0f}};
    for (size_t k = 0; k < bare; ++k) {
        const TerrainHandle patch = resources.add(flat(cells + 1, static_cast<float>(cells)), "test:patch" + std::to_string(k));
        stand(game.scene(), 2 + k, patch);
        dabbed.emplace_back(patch, 8.0f);
    }
    EntityId       meadow;
    TerrainHandle  field;
    TerrainWatch& seen = watchTerrains(game);
    // Every task runs here, between frames: it lands a frame after it began, a stroke later, so none is made of its asset as it is when it lands.
    HeldWorkers held;

    const auto chunksOf = [&](EntityId entity) {
        std::vector<uint64_t> versions;
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) {
            if (chunk.entity == entity) versions.push_back(resources.get(chunk.levels[0]).version());
        }
        return versions;
    };
    std::vector<uint64_t> before;
    int strokes = 0;
    int raised  = 0;  // The stroke by which every chunk of the hills was made again, the meadow showed, and its plants were all listed.
    int shown   = 0;
    int planted = 0;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        while (Vkm::Platform::runQueued()) {}
        if (strokes == 0) {
            if (!seen.isSettled()) return false;
            before = chunksOf(hillsGround);
            field  = resources.add(grassland(resources, 2 * cells + 1, 0.05f, 255), "test:meadow");
            meadow = stand(game.scene(), 2 + bare, field);
        }
        const std::vector<uint64_t> now = chunksOf(hillsGround);
        bool all = now.size() == before.size();
        for (size_t c = 0; all && c < now.size(); ++c) all = now[c] != before[c];
        if (raised == 0 && all) raised = strokes;
        if (shown == 0 && strokes > 0 && chunksOf(meadow).size() == 4u) shown = strokes;
        if (planted == 0 && shown > 0 && seen.frame().terrain->owed == 0) planted = strokes;
        ++strokes;
        for (const auto& [handle, radius] : dabbed) {
            TerrainAsset& edited = resources.edit(handle);
            resources.commit(handle, TerrainBrush::raise(edited, dabAt({0.0f, 0.0f}, radius, 1.0f), 0.01f));
        }
        return raised > 0 && planted > 0;
    }, steps);
    REQUIRE(ran > 0);
    REQUIRE(chunksOf(lawnGround).size() == 1u);
    CHECK(raised > 0);
    CHECK(shown > 0);
    CHECK(planted > 0);
}

} // namespace

TEST("terrains edited at random, while they arrive and after, by strokes, regrids, layers and entities coming and going, draw their plants on their ground in every frame and settle as a load of them leaves them, nothing owed and nothing left over") {
    for (uint32_t seed = 1; seed <= SEEDS; ++seed) {
        Fields fields;
        const Shown shown = edited(seed, fields);
        checkSame(seed, shown, loaded(fields));
    }
}

TEST("paint on a terrain is drawn in its weight map however it is said: everywhere, nowhere or twice in a frame, while it arrives, and in a chunk not read since a commit that said nothing") {
    enum class Said { Everywhere, Nowhere, Twice };
    // Eight chunks a side, more than a frame makes or reads, every vertex painted with its second layer.
    const uint32_t vertices = 8 * TerrainChunks::CELLS + 1;
    const int last = static_cast<int>(vertices) - 1;
    const auto repaint = [&](TerrainAsset& terrain) {
        for (size_t v = 0; v < terrain.vertexCount(); ++v) {
            terrain.weights[v * TerrainAsset::WEIGHTS_PER_VERTEX]     = 0;
            terrain.weights[v * TerrainAsset::WEIGHTS_PER_VERTEX + 1] = 255;
        }
    };
    // Whether the map a settled terrain draws holds its weights, the edits made by @p edit from its @p from -th frame, or from the one it settles in for 0.
    const auto drawn = [&](int from, const std::function<bool(ResourceManager&, TerrainHandle, int edits)>& edit) {
        Game game;
        ResourceManager& resources = game.resources();
        // A layer of plants, so a chunk's read is dearer than its weights alone.
        const TerrainHandle handle = resources.add(grassland(resources, vertices, 0.05f, 0), "test:field");
        addGround(game.scene(), handle);
        TerrainWatch& seen = watchTerrains(game);
        int edits = 0;
        bool done = false;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int frame) {
            if (!done && (edits > 0 || (from > 0 ? frame == from : seen.isSettled()))) {
                done = edit(resources, handle, edits++);
                return false;
            }
            return done && seen.isSettled();
        });
        REQUIRE(ran > 0);
        const MaterialAsset& material = resources.get(seen.frame().terrain->chunks.front().material);
        return resources.get(material.layerWeights).pixelData == resources.get(handle).weights;
    };

    for (const Said said : {Said::Everywhere, Said::Nowhere, Said::Twice}) {
        CHECK(drawn(3, [&](ResourceManager& resources, TerrainHandle handle, int) {
            TerrainAsset& edited = resources.edit(handle);
            repaint(edited);
            if (said == Said::Nowhere) resources.commit(handle);
            if (said == Said::Everywhere) resources.commit(handle, everywhere(edited));
            if (said == Said::Twice) {
                resources.commit(handle, GridRegion{0, 0, last, last / 2});
                resources.commit(handle, GridRegion{0, last / 2, last, last});
            }
            return true;
        }));
    }
    // Repainted whole and unsaid, then the frame after a dab said on its last chunk, which has not been read since: one that paints it, and one that raises it.
    const glm::vec2 far = glm::vec2(0.5f * static_cast<float>(last - static_cast<int>(TerrainChunks::CELLS)));
    for (const bool paints : {true, false}) {
        CHECK(drawn(0, [&](ResourceManager& resources, TerrainHandle handle, int edits) {
            TerrainAsset& edited = resources.edit(handle);
            const TerrainBrush::Dab dab = dabAt(far, 4.0f);
            if (edits == 0) {
                repaint(edited);
                resources.commit(handle);
            } else {
                resources.commit(handle, paints ? TerrainBrush::paint(edited, dab, 2) : TerrainBrush::raise(edited, dab, 2.0f));
            }
            return edits == 1;
        }));
    }
}

TEST("strokes every frame, in play and with the world still, hold back neither the chunks they owe, nor a terrain arriving, nor another's plants") {
    for (const int steps : {1, 0}) checkStrokesHoldNothingBack(steps);
}

TEST("a tile painted again, or erased, while a task grows its plants of the paint before lists what it is painted now, in that frame and from then on: the task's plants are dropped") {
    // The density everywhere as it settles, the tile's as the task grows it, and the tile's last. Erased where all is bare, the tile asks no plant and has none, so nothing grows it again.
    struct Painted {
        uint8_t first;
        uint8_t meanwhile;
        uint8_t last;
    };
    for (const Painted painted : {Painted{255, 0, 128}, Painted{0, 255, 0}}) {
        Game game;
        ResourceManager& resources = game.resources();
        // One chunk, a plant a square, with no collider: its triangles would be built on the workers this holds.
        const uint32_t cells = TerrainChunks::CELLS;
        const auto n = static_cast<int>(TerrainSystem::PLANT_TILE);
        TerrainAsset meadow = grassland(resources, cells + 1, 1.0f, painted.first);
        const TerrainHandle handle = resources.add(std::move(meadow), "test:meadow");
        stand(game.scene(), 0, handle);
        TerrainWatch& seen = watchTerrains(game);
        // A job that waited PROGRESS_FRAMES frames runs a piece whatever is left: the chunk's task is begun by then.
        const int begun = static_cast<int>(FrameWork::PROGRESS_FRAMES) + 1;

        std::optional<HeldWorkers> held;
        std::vector<glm::mat4> asked;  // As last painted.
        int since  = 0;
        int others = 0;                // Frames since that listed any other.
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
            if (!held) {
                if (!seen.isSettled()) return false;
                held.emplace();
                // Said nowhere: its chunk is read in its turn, and a task grows the tile.
                paintTile(resources.edit(handle), 0, 0, painted.meanwhile);
                resources.commit(handle);
                return false;
            }
            if (++since < begun) return false;
            if (since == begun) {
                // Under a brush, so its chunk is read at once, the task still out.
                paintTile(resources.edit(handle), 0, 0, painted.last);
                resources.commit(handle, GridRegion{0, 0, n, n});
                const TerrainAsset& terrain = resources.get(handle);
                asked = grownOn(TerrainWindow::of(terrain, everywhere(terrain)), everywhere(terrain));
                return false;
            }
            others += standing(listedPlants(*seen.frame().terrain)) == asked ? 0 : 1;
            // That task alone runs, and is published before any other does: what it listed would stay.
            if (since == begun + 1) Vkm::Platform::runQueued();
            if (since == 2 * begun + 1) held->release();
            return since > 2 * begun + 1 && seen.isSettled();
        });
        REQUIRE(ran > 0);
        CHECK(others == 0);
    }
}

TEST("a terrain gone is drawn under no other entity, whether the next takes its slot the same frame or a new world does, and whether it was whole or given another grid") {
    enum class Gone { Entity, World, Swapped };
    for (const Gone gone : {Gone::Entity, Gone::World, Gone::Swapped}) {
        for (const bool regridded : {false, true}) {
            Game game;
            ResourceManager& resources = game.resources();
            // One chunk, then eight a side: more than a frame makes.
            const TerrainHandle first = resources.add(flat(TerrainChunks::CELLS + 1, 32.0f), "test:first");
            const TerrainHandle next = resources.add(flat(8 * TerrainChunks::CELLS + 1, 256.0f), "test:next");
            const EntityId ground = addGround(game.scene(), first);
            Scene other;
            addGround(other, next);
            TerrainWatch& seen = watchTerrains(game);
            EntityId   taken;
            MeshHandle was;
            bool left  = false;
            bool drawn = false;
            const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
                const TerrainFrame& listed = *seen.frame().terrain;
                if (left) {
                    for (const TerrainChunk& chunk : listed.chunks) drawn = drawn || chunk.levels[0] == was;
                    return listed.chunks.size() == 64u;
                }
                if (!was) {
                    if (!seen.isSettled()) return false;
                    was = listed.chunks.front().levels[0];
                    if (regridded) {
                        REQUIRE(resources.edit(first).resample(8 * TerrainChunks::CELLS + 1));
                        resources.commit(first);
                        return false;
                    }
                }
                // Regridded, it is drawn as it was while the new grid is made.
                CHECK(listed.chunks.size() == 1u);
                if (gone == Gone::Entity) game.scene().destroyEntity(ground);
                if (gone == Gone::World) game.scene().clear();
                if (gone == Gone::Swapped) game.scene().swap(other);
                else taken = addGround(game.scene(), next);
                left = true;
                return false;
            });
            REQUIRE(ran > 0);
            CHECK((gone == Gone::Swapped || taken.slot() == ground.slot()));
            CHECK(!drawn);
            CHECK(!resources.isAlive(was));
        }
    }
}

TEST("another asset graph leaves nothing listed of the terrains of the one before it, their plants among it") {
    Game game;
    ResourceManager& resources = game.resources();
    addGround(game.scene(), resources.add(grassland(resources, TerrainChunks::CELLS + 1, 1.0f, 255), "test:field"));
    TerrainWatch& seen = watchTerrains(game);
    size_t plants = 0;
    REQUIRE(game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (plants > 0) return true;
        if (!seen.isSettled()) return false;
        plants = listedCount(*seen.frame().terrain);
        resources.clear();
        return false;
    }) > 0);
    CHECK(plants > 0);
    CHECK(seen.frame().terrain->chunks.empty());
    CHECK(listedCount(*seen.frame().terrain) == 0u);
}
