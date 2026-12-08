// Terrains edited at random - strokes said and unsaid, regrids, layers, entities and worlds coming and going - settle as a load of them would leave them, by seed.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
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
#include "engine_defaults.h"
#include "resource/resource_manager.h"
#include "system/render/render_system.h"
#include "system/terrain/terrain_brush.h"
#include "system/terrain/terrain_chunks.h"
#include "system/terrain/terrain_plant_space.h"
#include "system/terrain/terrain_plants.h"
#include "system/terrain/terrain_system.h"
#include "system/terrain/terrain_window.h"

#include "harness/check.h"
#include "harness/fields.h"
#include "harness/watch.h"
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
    const MeshHandle     mesh  = resources.findOrAdd<MeshAsset>(name, [] { return engineShape(EngineDefaults::Shapes::CUBE); });
    const MaterialHandle green = resources.findOrAdd<MaterialAsset>("test:green", [] { return MaterialAsset{}; });
    return {mesh, green, glm::mat4(1.0f), {}, {}};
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
    const float half   = 0.5f * terrain.size;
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
    std::vector<TerrainAsset>          assets;
    std::vector<std::optional<size_t>> stands;  ///< By entity, the asset it draws, or none.
};

struct Shown {
    struct Ground {
        std::vector<uint64_t>  chunks;   ///< A key of every level of each, as its mesh holds it.
        std::vector<uint8_t>   weights;  ///< The map's texels.
        std::vector<glm::mat4> plants;   ///< Where they stand (standing()).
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
        std::vector<TerrainPlantDraw> plants;
        for (const TerrainPlantGroup& group : frame.plantGroups) {
            if (group.count == 0 || !(frame.placements[group.placement].entity == entity)) continue;
            for (uint32_t p = group.first; p < group.first + group.count; ++p) plants.push_back(frame.plants[p]);
        }
        ground.plants = standing(plants);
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
    for (uint32_t which = 0; which < 3; ++which) tuft(game.resources(), which);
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
    auto  owned  = std::make_unique<Uploader>();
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
        const size_t        at     = pick(dice, TERRAINS);
        EntityId&           entity = entities[at];
        TerrainAsset&       asset  = resources.edit(handle);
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

constexpr uint32_t ACROSS = 4;               // Chunks a side of the fields one chunk of which is followed.
constexpr uint32_t BESIDE = 2 * ACROSS + 1;  // The chunk followed: a stroke on its edge with the next has its center in the next.

TerrainAsset fieldOf(ResourceManager& resources, bool planted) {
    const uint32_t vertices = ACROSS * TerrainChunks::CELLS + 1;
    if (planted) return grassland(resources, vertices, 0.25f, 255);
    return flat(vertices, static_cast<float>(vertices - 1));
}

struct Beside {
    uint64_t               levels = 0;  // A key of its finest.
    std::vector<glm::mat4> plants;      // Where they stand.

    bool operator==(const Beside& other) const { return levels == other.levels && plants == other.plants; }
};

std::vector<glm::mat4> grownOn(const TerrainWindow& window, const GridRegion& on) {
    std::vector<TerrainPlants::Plant> grown;
    TerrainPlants::grow(window, 1.0f, on.i0, on.i1, on.j0, on.j1, grown);
    std::vector<TerrainPlantDraw> plants(grown.size());
    for (size_t p = 0; p < grown.size(); ++p) plants[p].model = grown[p].local;
    return standing(plants);
}

Beside besideOf(const TerrainAsset& terrain) {
    const auto n = static_cast<int>(TerrainChunks::CELLS);
    const auto i = static_cast<int>(BESIDE % ACROSS);
    const auto j = static_cast<int>(BESIDE / ACROSS);
    const TerrainWindow window = TerrainWindow::of(terrain, everywhere(terrain));
    const GridRegion    on     = {i * n, j * n, (i + 1) * n, (j + 1) * n};
    return {meshKey(TerrainChunks::build(window, BESIDE % ACROSS, BESIDE / ACROSS, 0)), grownOn(window, on)};
}

Beside besideDrawn(const ResourceManager& resources, const TerrainFrame& frame) {
    const auto n = static_cast<float>(TerrainChunks::CELLS);
    std::vector<TerrainPlantDraw> plants;
    for (const TerrainPlantDraw& plant : listedPlants(frame)) {
        const glm::vec3 at(plant.model[3]);
        if (at.x >= -n && at.x < 0.0f && at.z >= 0.0f && at.z < n) plants.push_back(plant);
    }
    return {meshKey(resources.get(frame.chunks[BESIDE].levels[0])), standing(plants)};
}

void checkMadeAtOnce(bool undoes) {
    Game game;
    ResourceManager& resources = game.resources();
    const TerrainHandle handle = resources.add(fieldOf(resources, !undoes), "test:field");
    // With no collider: its triangles would be built on the workers this holds.
    stand(game.scene(), 0, handle);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);
    // Dabs under a tile in radius, half a chunk into the third row: the first on the edge of BESIDE and the next chunk, made at once in the next and by a task in BESIDE; the second at the middle of BESIDE, on other tiles, made at once there.
    const float half   = static_cast<float>(TerrainChunks::CELLS) / 2.0f;
    const auto  stroke = [&](float x) {
        TerrainAsset& edited = resources.edit(handle);
        const GridRegion touched = TerrainBrush::raise(edited, dabAt({x, half}, 6.0f), 1.0f);
        resources.commit(handle, touched);
        return touched;
    };
    // Or the heights before the first again, said as a brush over BESIDE says them: what the first touched, then its part in BESIDE, which is made at once.
    std::vector<float> flatHeights;
    GridRegion         first;
    GridRegion         inBeside;
    const auto undo = [&] {
        resources.edit(handle).heights = flatHeights;
        resources.commit(handle, first);
        resources.commit(handle, inBeside);
    };
    const auto drawn = [&] { return besideDrawn(resources, *seen.frame().terrain); };
    // A job that waited PROGRESS_FRAMES frames runs a piece whatever is left: BESIDE's task is begun by then.
    const int begun = static_cast<int>(FrameWork::PROGRESS_FRAMES) + 1;

    std::optional<HeldWorkers> held;
    Beside made;              // As the second stroke left the asset.
    bool moved    = false;    // The first moved plants of BESIDE, where it has any.
    bool released = false;
    bool atOnce   = false;    // Drawn as made the frame the second stroke landed, the workers held.
    int  since    = 0;        // Frames since the first stroke.
    int  older    = 0;        // Frames after it that drew BESIDE otherwise.
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!held) {
            if (!seen.isSettled()) return false;
            held.emplace();
            flatHeights = resources.get(handle).heights;
            first       = stroke(0.0f);
            moved       = besideOf(resources.get(handle)).plants != drawn().plants;
            inBeside    = first;
            inBeside.i1 = std::min(first.i1, static_cast<int>(2 * TerrainChunks::CELLS) - 1);
            return false;
        }
        ++since;
        if (since == begun) {
            if (undoes) undo();
            else        stroke(-half);
            made = besideOf(resources.get(handle));
            return false;
        }
        if (since == begun + 1) {
            atOnce = drawn() == made;
            held->release();
            released = true;
            return false;
        }
        if (released) older += drawn() == made ? 0 : 1;
        return released && seen.isSettled();
    });
    REQUIRE(ran > 0);
    // What the undo says of BESIDE lies in it.
    REQUIRE(inBeside.i0 >= static_cast<int>(TerrainChunks::CELLS));
    REQUIRE(!inBeside.empty());
    REQUIRE(moved == !undoes);
    CHECK(atOnce);
    CHECK(older == 0);
}

void checkStrokesHoldNothingBack(int steps) {
    Game game;
    ResourceManager& resources = game.resources();
    // One chunk whose plants are all every terrain may draw, so the one under a dab is the dearest a frame makes at once; bare chunks, each made at once under its dab; eight chunks a side, all raised by one dab; and one of plants, which arrives as the strokes begin. None has a collider, whose triangles would be built on the held workers.
    const uint32_t cells   = TerrainChunks::CELLS;
    const float    densest = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS) / static_cast<float>(cells * cells);
    const size_t   bare    = 8;
    const TerrainHandle lawn  = resources.add(grassland(resources, cells + 1, densest, 255), "test:lawn");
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
    const int      last     = static_cast<int>(vertices) - 1;
    const auto     repaint  = [&](TerrainAsset& terrain) {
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
        int  edits = 0;
        bool done  = false;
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

TEST("a terrain whose last plant layer is taken away as its plants grow owes nothing once it is read") {
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, a tile asking a quarter of what one may make.
    TerrainAsset terrain = grassland(resources, 2 * TerrainChunks::CELLS + 1, static_cast<float>(TerrainSystem::MAX_TILE_DRAWS) / 256.0f, 255);
    const TerrainHandle handle = resources.add(std::move(terrain), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    bool taken = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& listed = *seen.frame().terrain;
        // Taken the frame it shows, as its tiles begin to grow.
        if (!taken && !listed.chunks.empty()) {
            resources.edit(handle).foliage.clear();
            resources.commit(handle);
            taken = true;
            return false;
        }
        return taken && seen.isSettled();
    });
    CHECK(ran > 0);
    CHECK(listedCount(*seen.frame().terrain) == 0u);
}

TEST("plant layers in each other's place grow what they grew, the commit saying that no vertex moved: each layer's paint is its own, not its place's") {
    Game game;
    ResourceManager& resources = game.resources();
    // Four chunks a side, 1 m squares. A layer painted nowhere asks so much where it is painted that the other's paint, taken for its, would pass what every terrain may draw; the other, painted everywhere, asks a quarter of that.
    const uint32_t side    = 4 * TerrainChunks::CELLS;
    const auto     squares = static_cast<float>(side * side);
    const auto     budget  = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS);
    TerrainAsset terrain   = grassland(resources, side + 1, 4.0f * budget / squares, 0);
    terrain.foliage.push_back(terrain.foliage.front());
    terrain.foliage[1].density.assign(terrain.vertexCount(), 255);
    terrain.foliage[1].perSquareMeter = 0.25f * budget / squares;
    terrain.foliage[1].seed           = 1;
    const TerrainHandle handle = resources.add(std::move(terrain), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    std::vector<glm::mat4> before;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        if (!before.empty()) return true;
        before = standing(listedPlants(*seen.frame().terrain));
        REQUIRE(!before.empty());
        TerrainAsset& edited = resources.edit(handle);
        std::swap(edited.foliage[0], edited.foliage[1]);
        resources.commit(handle, GridRegion{});
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(standing(listedPlants(*seen.frame().terrain)) == before);
}

TEST("a plant layer of no paint put before a painted one grows nothing, and the painted one grows what it grew, though it asks past what every terrain may draw") {
    Game game;
    ResourceManager& resources = game.resources();
    // Four chunks a side, 1 m squares, its one layer painted everywhere and asking twice what every terrain may draw; the layer put before it has no paint, which only its size tells from the other's.
    const uint32_t side    = 4 * TerrainChunks::CELLS;
    const auto     squares = static_cast<float>(side * side);
    const auto     budget  = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS);
    const TerrainHandle handle = resources.add(grassland(resources, side + 1, 2.0f * budget / squares, 255), "test:field");
    addGround(game.scene(), handle);
    TerrainWatch& seen = watchTerrains(game);
    std::vector<glm::mat4> before;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!seen.isSettled()) return false;
        if (!before.empty()) return true;
        before = standing(listedPlants(*seen.frame().terrain));
        REQUIRE(!before.empty());
        TerrainAsset& edited = resources.edit(handle);
        edited.foliage.insert(edited.foliage.begin(), TerrainFoliage{});
        resources.commit(handle);
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(standing(listedPlants(*seen.frame().terrain)) == before);
}

TEST("a terrain given another asset at the version the last one had is read by that one's plant layers from that frame: the pages of their plants begin in it") {
    Game game;
    ResourceManager& resources = game.resources();
    const TerrainHandle planted = resources.add(grassland(resources, TerrainChunks::CELLS + 1, 1.0f, 255), "test:planted");
    const TerrainHandle bare    = resources.add(flat(TerrainChunks::CELLS + 1, 32.0f), "test:bare");
    const EntityId ground = addGround(game.scene(), bare);
    TerrainWatch& seen = watchTerrains(game);
    bool given = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (given) return true;
        if (!seen.isSettled()) return false;
        REQUIRE(resources.get(planted).version() == resources.get(bare).version());
        REQUIRE(seen.frame().terrain->plants.capacity() == 0u);
        game.scene().get<Terrain>(ground).terrain = planted;
        given = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(seen.frame().terrain->plants.capacity() > 0u);
}

TEST("strokes every frame, in play and with the world still, hold back neither the chunks they owe, nor a terrain arriving, nor another's plants") {
    for (const int steps : {1, 0}) checkStrokesHoldNothingBack(steps);
}

TEST("the chunks job and the tiles job each begin as many tasks as the pool has workers, so the chunks a stroke owes never hold back the tiles a share changed by it asks for") {
    const size_t workers = Vkm::Platform::workerCount();
    REQUIRE(workers > 0);
    Game game;
    ResourceManager& resources = game.resources();
    // Two fields of more chunks than the pool has workers, 1 m squares: one asking all every terrain may draw, the other bare. Painted whole, the bare one owes every chunk again, and asking as much, halves the share, so the first's tiles are grown again.
    uint32_t side = 1;
    while (side * side <= workers) side *= 2;
    const uint32_t cells   = side * TerrainChunks::CELLS;
    const auto     squares = static_cast<float>(cells * cells);
    const float    densest = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS) / squares;
    const TerrainHandle lawn = resources.add(grassland(resources, cells + 1, densest, 255), "test:lawn");
    const TerrainHandle bare = resources.add(grassland(resources, cells + 1, densest, 0), "test:bare");
    // With no collider: its triangles would be built on the workers this holds.
    stand(game.scene(), 0, lawn);
    stand(game.scene(), 1, bare);
    TerrainWatch& seen = watchTerrains(game);
    // A job with work runs a piece within PROGRESS_FRAMES frames: each begins all it may by then.
    const int begun = static_cast<int>(2 * workers * FrameWork::PROGRESS_FRAMES) + 1;

    std::optional<HeldWorkers> held;
    int    since    = 0;
    size_t queued   = 0;  // The tasks the jobs began, the workers held.
    bool   released = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!held) {
            if (!seen.isSettled()) return false;
            held.emplace();
            TerrainAsset& edited = resources.edit(bare);
            std::fill(edited.foliage[0].density.begin(), edited.foliage[0].density.end(), uint8_t{255});
            resources.commit(bare, everywhere(edited));
            return false;
        }
        if (released) return seen.isSettled();
        if (++since < begun) return false;
        while (Vkm::Platform::runQueued()) ++queued;
        held->release();
        released = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(queued == 2 * workers);
}

TEST("a terrain edited every frame while it arrives is shown once made whole and up, though the renderer takes a map or a mesh changed under it from its beginning again, and then as it was edited") {
    Game game;
    ResourceManager& resources = game.resources();
    auto owned = std::make_unique<Uploader>();
    Uploader& uploader = *owned;
    // A job that waited PROGRESS_FRAMES frames runs a piece whatever is left, and every task runs here, between frames: a chunk is read, made and published within CYCLE frames. The strokes lie over UNDER chunks, which are made again faster than the renderer takes an asset, so a ground that followed the strokes would never be up.
    constexpr int CYCLE  = 2 * (static_cast<int>(FrameWork::PROGRESS_FRAMES) + 1);
    constexpr int UNDER  = 4;
    constexpr int PIECES = UNDER * CYCLE + 1;
    uploader.take(true, true);
    uploader.takeIn(PIECES);
    game.systems().render.setBackend(std::move(owned), game.engine().window());
    // Four chunks a side, raised at its middle and painted another layer there each frame from the one it arrives in.
    const TerrainHandle handle = resources.add(fieldOf(resources, false), "test:field");
    stand(game.scene(), 0, handle);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);
    uint32_t strokes = 0;
    const auto stroke = [&] {
        TerrainAsset& edited = resources.edit(handle);
        const TerrainBrush::Dab dab = dabAt({3.0f, 3.0f}, 6.0f);
        GridRegion touched = TerrainBrush::raise(edited, dab, 0.1f);
        touched.add(TerrainBrush::paint(edited, dab, 1 + strokes++ % 2));
        resources.commit(handle, touched);
    };
    // Every chunk is made once, one after another, and those under the strokes once more by tasks begun before the ground was whole. Then all of it goes up.
    constexpr int SHOWS_BY = static_cast<int>(ACROSS * ACROSS + UNDER) * CYCLE + 2 * (PIECES + 1);

    // Stroked every frame until it shows, and the frame it does.
    std::optional<HeldWorkers> held(std::in_place);
    bool shown = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int frame) {
        if (shown || frame > SHOWS_BY) return !shown || seen.isSettled();
        while (Vkm::Platform::runQueued()) {}
        shown = !seen.frame().terrain->chunks.empty();
        if (shown) held.reset();
        stroke();
        return false;
    });
    REQUIRE(ran > 0);
    REQUIRE(shown);
    // Its middle chunk and its weights as the last stroke left them.
    const TerrainFrame& frame   = *seen.frame().terrain;
    const TerrainAsset& terrain = resources.get(handle);
    const TerrainWindow window  = TerrainWindow::of(terrain, everywhere(terrain));
    const MeshAsset     middle  = TerrainChunks::build(window, 2, 2, 0);
    REQUIRE(frame.chunks.size() == 16u);
    CHECK(meshKey(resources.get(frame.chunks[10].levels[0])) == meshKey(middle));
    CHECK(resources.get(resources.get(frame.chunks[10].material).layerWeights).pixelData == terrain.weights);
}

TEST("a chunk a stroke makes at once is drawn as made from then on, its plants on it in that frame, though a task begun on it before grows some of them: what that task made of the asset as it was is dropped") {
    checkMadeAtOnce(false);
}

TEST("a chunk a stroke takes back to what it draws, while a task of the stroke before is out, is made at once all the same and drawn as made from then on: that task is dropped when it comes") {
    checkMadeAtOnce(true);
}

TEST("a chunk stroked every frame is drawn as each of its tasks made it, though the stroke after moved it before the task landed, and its plants stand on the ground drawn in every frame") {
    Game game;
    ResourceManager& resources = game.resources();
    const TerrainHandle handle = resources.add(fieldOf(resources, true), "test:field");
    // With no collider: its triangles would be built on the workers this holds.
    stand(game.scene(), 0, handle);
    addEye(game.scene());
    TerrainWatch& seen = watchTerrains(game);
    // The center of each stroke lies in the next chunk, made at once, and its rim in BESIDE, made by a task.
    const auto stroke = [&] {
        TerrainAsset& edited = resources.edit(handle);
        resources.commit(handle, TerrainBrush::raise(edited, dabAt({4.0f, 16.0f}, 10.0f, 1.0f), 0.1f));
        return besideOf(resources.get(handle));
    };
    const auto drawn = [&] { return besideDrawn(resources, *seen.frame().terrain); };
    // Frames a task is out, so strokes land between its beginning and its end; and enough of them for a task to be begun, run and published twice over, each piece waiting PROGRESS_FRAMES frames at the most.
    constexpr size_t OUT     = 3;
    constexpr size_t STROKES = 2 * OUT * (FrameWork::PROGRESS_FRAMES + 1);

    std::optional<HeldWorkers> held;
    std::vector<Beside> asked;      // BESIDE as each stroke left the asset, as it was before them first.
    size_t newest   = 0;            // The last of them drawn while the strokes went on.
    int    landed   = 0;            // How often it was another.
    bool   together = true;         // Every frame drew one of them whole, none older than the frame before did.
    bool   released = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!held) {
            if (!seen.isSettled()) return false;
            held.emplace();
            asked.push_back(besideOf(resources.get(handle)));
        }
        if (released) return seen.isSettled();
        const auto at = std::find(asked.begin() + static_cast<std::ptrdiff_t>(newest), asked.end(), drawn());
        together = together && at != asked.end();
        if (at != asked.end()) {
            const auto found = static_cast<size_t>(at - asked.begin());
            landed += found == newest ? 0 : 1;
            newest = found;
        }
        if (asked.size() <= STROKES) {
            asked.push_back(stroke());
            if (asked.size() % OUT == 0) Vkm::Platform::runQueued();
            return false;
        }
        held->release();
        released = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(together);
    // One may land before the next could begin, whatever lets it: twice, and tasks take turns.
    CHECK(landed > 1);
    CHECK(drawn() == asked.back());
}

TEST("plants stand on the ground drawn in every frame, each drawn by its own layer's mesh, though the plant layers change while a task makes their chunk: by a commit, by a plant's mesh changed in place, or put in each other's place") {
    REQUIRE(Vkm::Platform::workerCount() > 0);
    enum class Change { Density, Mesh, Places };
    for (const Change change : {Change::Density, Change::Mesh, Change::Places}) {
        Game game;
        ResourceManager& resources = game.resources();
        TerrainAsset meadow = fieldOf(resources, true);
        TerrainFoliage other = meadow.foliage[0];
        other.parts = {tuft(resources, 1)};
        other.seed  = 7;
        meadow.foliage.push_back(other);
        const TerrainHandle handle = resources.add(std::move(meadow), "test:field");
        // With no collider: its triangles would be built on the workers this holds.
        stand(game.scene(), 0, handle);
        TerrainWatch& seen = watchTerrains(game);
        // A job that waited PROGRESS_FRAMES frames runs a piece whatever is left: a task is begun by then.
        const int begun = static_cast<int>(FrameWork::PROGRESS_FRAMES) + 1;

        std::optional<HeldWorkers> held;
        std::map<std::pair<float, float>, uint32_t> meshes;  // By where a plant stood as the field settled, its mesh.
        float off   = 0.0f;
        bool  own   = true;
        int   since = 0;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
            const TerrainFrame& frame = *seen.frame().terrain;
            if (!held) {
                if (!seen.isSettled()) return false;
                held.emplace();
                for (const TerrainPlantDraw& plant : listedPlants(frame)) {
                    meshes[{plant.model[3].x, plant.model[3].z}] = plant.mesh.key.index;
                }
                // Around the corner of four chunks: one of them is made at once, the others by tasks.
                TerrainAsset& edited = resources.edit(handle);
                resources.commit(handle, TerrainBrush::raise(edited, dabAt({4.0f, 4.0f}, 12.0f), 2.0f));
                return false;
            }
            off = std::max(off, offGround(resources, frame));
            for (const TerrainPlantDraw& plant : listedPlants(frame)) {
                const auto was = meshes.find({plant.model[3].x, plant.model[3].z});
                own = own && (was == meshes.end() || was->second == plant.mesh.key.index);
            }
            if (++since == begun) {
                if (change == Change::Mesh) {
                    MeshAsset& cube = resources.edit(other.parts[0].mesh);
                    for (Vertex& vertex : cube.vertices) vertex.position *= 2.0f;
                    cube.computeAndSetBounds();
                    resources.commit(other.parts[0].mesh);
                    return false;
                }
                std::vector<TerrainFoliage>& layers = resources.edit(handle).foliage;
                if (change == Change::Density) layers[0].perSquareMeter *= 0.5f;
                else                           std::swap(layers[0], layers[1]);
                resources.commit(handle, GridRegion{});
            }
            if (since == begun + 1) held->release();
            return since > begun + 1 && seen.isSettled();
        });
        REQUIRE(ran > 0);
        REQUIRE(!meshes.empty());
        CHECK(off < ON_GROUND);
        CHECK(own);
        // Settled, it grows what its layers ask now, each plant in its mesh's bounds as they are now.
        const TerrainAsset& terrain = resources.get(handle);
        const std::vector<TerrainPlantDraw> plants = listedPlants(*seen.frame().terrain);
        CHECK(standing(plants) == grownOn(TerrainWindow::of(terrain, everywhere(terrain)), everywhere(terrain)));
        CHECK(std::all_of(plants.begin(), plants.end(), [&](const TerrainPlantDraw& plant) {
            const Math::AABB bounds = Math::transform(plant.model, resources.get(plant.mesh).bounds);
            return bounds.min == plant.bounds.min && bounds.max == plant.bounds.max;
        }));
    }
}

TEST("a tile whose stroke takes its plants past twice MAX_PLANT_DRAWS keeps those it has until others are thinned, or is bare where the stroke moved its ground, and no plant is drawn off its ground") {
    REQUIRE(Vkm::Platform::workerCount() > 0);
    // One chunk each of 1 m squares. The first asks the budget and the last a little. Then each is painted full, a frame apart, and made at once under its stroke. The workers held, none is thinned: those before the last come close to twice the budget, so most of the last's tiles find no room.
    struct Painted {
        float   share;    // Of the budget, its ask painted full.
        uint8_t density;  // Before it is.
    };
    const uint32_t cells = TerrainChunks::CELLS;
    const float    full  = static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS) / static_cast<float>(cells * cells);
    const long     tiles = cells * cells / (TerrainSystem::PLANT_TILE * TerrainSystem::PLANT_TILE);
    for (const bool raised : {true, false}) {
        Game game;
        ResourceManager& resources = game.resources();
        std::vector<TerrainHandle> fields;
        EntityId last;
        for (const Painted& field : {Painted{1.0f, 255}, Painted{1.0f, 0}, Painted{2.0f, 0}, Painted{4.0f, 4}}) {
            TerrainAsset made = grassland(resources, cells + 1, field.share * full, field.density);
            fields.push_back(resources.add(std::move(made), "test:field" + std::to_string(fields.size())));
            // With no collider: its triangles would be built on the workers this holds.
            last = stand(game.scene(), fields.size(), fields.back());
        }
        TerrainWatch& seen = watchTerrains(game);
        // The last's tiles that have plants.
        const auto planted = [&] {
            const TerrainFrame& frame = *seen.frame().terrain;
            return static_cast<long>(std::count_if(frame.plantGroups.begin(), frame.plantGroups.end(), [&](const TerrainPlantGroup& group) {
                return group.count > 0 && frame.placements[group.placement].entity == last;
            }));
        };

        std::optional<HeldWorkers> held;
        size_t painted  = 1;
        long   before   = 0;     // Those tiles as the fields settled.
        long   after    = 0;     // And as the last was painted.
        float  off      = 0.0f;
        bool   released = false;
        const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
            if (!held) {
                if (!seen.isSettled()) return false;
                held.emplace();
                before = planted();
            }
            off = std::max(off, offGround(resources, *seen.frame().terrain));
            if (painted < fields.size()) {
                TerrainAsset& edited = resources.edit(fields[painted]);
                std::fill(edited.foliage[0].density.begin(), edited.foliage[0].density.end(), uint8_t{255});
                if (raised && painted + 1 == fields.size()) std::fill(edited.heights.begin(), edited.heights.end(), 2.0f);
                resources.commit(fields[painted], everywhere(edited));
                ++painted;
                return false;
            }
            if (released) return seen.isSettled();
            after = planted();
            held->release();
            released = true;
            return false;
        });
        REQUIRE(ran > 0);
        REQUIRE(before == tiles);
        CHECK((after < tiles) == raised);
        CHECK(off < ON_GROUND);
        CHECK(planted() == tiles);
    }
}

TEST("a chunk whose task lands after the share of every ask moved takes its levels and its plants together, and the tiles passed over while the task made it are looked at then") {
    REQUIRE(Vkm::Platform::workerCount() > 0);
    Game game;
    ResourceManager& resources = game.resources();
    // One chunk each, 1 m squares: the field asks half of what every terrain may draw, and the lawn, bare until it is painted, one and a half times it. Both then grow half their ask, a whole number of plants a square.
    const uint32_t cells   = TerrainChunks::CELLS;
    const auto     squares = static_cast<float>(cells * cells);
    const float    half    = 0.5f * static_cast<float>(TerrainPlants::MAX_PLANT_DRAWS) / squares;
    const TerrainHandle field = resources.add(grassland(resources, cells + 1, half, 255), "test:field");
    const TerrainHandle lawn  = resources.add(grassland(resources, cells + 1, 3.0f * half, 0), "test:lawn");
    // With no collider: its triangles would be built on the workers this holds.
    const EntityId ground = stand(game.scene(), 0, field);
    stand(game.scene(), 1, lawn);
    TerrainWatch& seen = watchTerrains(game);
    const auto version = [&] {
        for (const TerrainChunk& chunk : seen.frame().terrain->chunks) {
            if (chunk.entity == ground) return resources.get(chunk.levels[0]).version();
        }
        return uint64_t{0};
    };
    // Whether every plant of the field stands at the height @p heightOf says.
    const auto standAt = [&](const std::function<float(const glm::vec3&)>& heightOf) {
        const TerrainFrame& frame = *seen.frame().terrain;
        for (const TerrainPlantGroup& group : frame.plantGroups) {
            if (group.count == 0 || !(frame.placements[group.placement].entity == ground)) continue;
            for (uint32_t p = group.first; p < group.first + group.count; ++p) {
                const glm::vec3 at(frame.plants[p].model[3]);
                if (std::abs(at.y - heightOf(at)) > 1e-3f) return false;
            }
        }
        return true;
    };
    // A job that waited PROGRESS_FRAMES frames runs a piece whatever is left: the field's task is begun by then.
    const int begun = static_cast<int>(FrameWork::PROGRESS_FRAMES) + 1;

    std::optional<HeldWorkers> held;
    uint64_t flatMade = 0;      // The field's finest level's version before it was raised.
    bool     stood    = true;   // In every frame since, the field's plants stood on the levels it drew.
    bool     released = false;
    int      since    = 0;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        if (!held) {
            if (!seen.isSettled()) return false;
            held.emplace();
            flatMade = version();
            // Half its columns raised, said nowhere: a task makes its levels again, and grows the tiles raised alone.
            TerrainAsset& edited = resources.edit(field);
            for (size_t v = 0; v < edited.vertexCount(); ++v) {
                edited.heights[v] = v % (cells + 1) <= cells / 2 ? 2.0f : 0.0f;
            }
            resources.commit(field);
            return false;
        }
        const TerrainAsset& raised = resources.get(field);
        const bool isRaised = version() != flatMade;
        stood = stood && standAt([&](const glm::vec3& at) {
            return isRaised ? raised.heightAt(at.x, at.z) : 0.0f;
        });
        ++since;
        if (since < begun || released) return released && seen.isSettled();
        if (since == begun) {
            // The lawn is made at once, which halves the share.
            TerrainAsset& edited = resources.edit(lawn);
            std::fill(edited.foliage[0].density.begin(), edited.foliage[0].density.end(), uint8_t{255});
            resources.commit(lawn, everywhere(edited));
            return false;
        }
        // Every tile is looked at for the share, the field's passed over, and its task is all that is left.
        if (seen.frame().terrain->working > 1) return false;
        held->release();
        released = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(stood);
    CHECK(version() != flatMade);
    CHECK(listedCount(*seen.frame().terrain) == TerrainPlants::MAX_PLANT_DRAWS);
}

TEST("a terrain that shows while a task makes a chunk of it again looks at that chunk's tiles once the task lands, so it owes nothing, though none of them asks a plant") {
    const size_t workers = Vkm::Platform::workerCount();
    REQUIRE(workers > 0);
    Game game;
    ResourceManager& resources = game.resources();
    // Two chunks a side, the plant layer painted nowhere. With no collider: its triangles would be built on the workers this holds.
    const uint32_t vertices = 2 * TerrainChunks::CELLS + 1;
    const TerrainHandle handle = resources.add(grassland(resources, vertices, 1.0f, 0), "test:bare");
    stand(game.scene(), 0, handle);
    TerrainWatch& seen = watchTerrains(game);
    // What it owes: its chunks, its showing and its tiles.
    const uint32_t side  = TerrainChunks::CELLS / TerrainSystem::PLANT_TILE;
    const uint32_t tiles = side * side;  // Of a chunk.
    const uint32_t made  = 4 * tiles + 1;
    // A job that waited PROGRESS_FRAMES frames runs a piece whatever is left: within these a task run is published and the next begun.
    const int apart = 2 * (static_cast<int>(FrameWork::PROGRESS_FRAMES) + 1);

    // A task runs here alone, the oldest, so each lands in the order they were begun.
    HeldWorkers held;
    int  since    = 0;
    bool stroked  = false;
    bool waited   = false;  // It showed, its first chunk's second task all that was left of what works.
    bool released = false;
    const int ran = game.runUntil(FRAMES_AT_MOST, [&](int) {
        const TerrainFrame& frame = *seen.frame().terrain;
        if (released) return seen.isSettled();
        if (frame.owed > made) {
            if (!stroked && frame.owed == made + 3) {
                // The first chunk is made, and moves before the others are: the last task begun makes it again.
                resources.edit(handle).heights[0] = 1.0f;
                resources.commit(handle, GridRegion{0, 0, 0, 0});
                stroked = true;
            }
            if (++since % apart == 0) Vkm::Platform::runQueued();
            return false;
        }
        if (frame.chunks.empty() || frame.working > 1) return false;
        waited = frame.working == 1 && frame.owed == tiles;
        held.release();
        released = true;
        return false;
    });
    REQUIRE(ran > 0);
    CHECK(stroked);
    // One worker has one task out at a time: the last chunk's, as it is made whole.
    CHECK(waited == (workers > 1));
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
        const auto     n     = static_cast<int>(TerrainSystem::PLANT_TILE);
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
            const TerrainHandle next  = resources.add(flat(8 * TerrainChunks::CELLS + 1, 256.0f), "test:next");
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

TEST("terrains coming and going take no more places in what a frame lists than stand at once, each gone giving its own back") {
    Game game;
    const TerrainHandle handle = game.resources().add(flat(TerrainChunks::CELLS + 1, 32.0f), "test:field");
    Watch& seen = watch(game);
    std::vector<EntityId> standing = {addGround(game.scene(), handle)};
    size_t most = 0;
    game.run(16, [&](int) {
        most = std::max(most, seen.frame().terrain->placements.size());
        // One comes beside the last, which goes the frame after, so neither takes the other's slot.
        if (standing.size() < 2) {
            standing.push_back(addGround(game.scene(), handle));
            return;
        }
        game.scene().destroyEntity(standing.front());
        standing.erase(standing.begin());
    });
    CHECK(most == 2u);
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
