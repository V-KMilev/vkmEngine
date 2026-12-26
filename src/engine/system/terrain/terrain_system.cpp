#define VKM_LOG_CATEGORY "TERRAIN"

#include "system/terrain/terrain_system.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>

#include "vkm_log/assert.h"
#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "base/fnv1a.h"
#include "base/profiler.h"
#include "core/frame/asset_uploads.h"
#include "core/frame/hidden_set.h"
#include "core/frame_work.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/scene/transform.h"
#include "ecs/component/scene/world_transform.h"
#include "ecs/scene.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr uint32_t TILES_A_CHUNK = TerrainChunks::CELLS / TerrainSystem::PLANT_TILE;  ///< Along one side.
static_assert(TILES_A_CHUNK * TerrainSystem::PLANT_TILE == TerrainChunks::CELLS, "a chunk holds whole tiles");

constexpr uint64_t TILE_PAINT = uint64_t{TerrainSystem::PLANT_TILE} * TerrainSystem::PLANT_TILE * TerrainPlants::FULL_SQUARE;  ///< The most a layer paints of a tile.
static_assert(TILE_PAINT <= std::numeric_limits<uint16_t>::max(), "a tile counts a layer's paint in 16 bits");

constexpr int RING = 1;  ///< The ring of heights round a chunk's vertices that making it reads, for its normals and for plants at its edge.

// Its rims included; @p per chunks a side.
GridRegion chunkVertices(uint32_t chunk, uint32_t per) {
    const auto n = static_cast<int>(TerrainChunks::CELLS);
    const int  i = static_cast<int>(chunk % per) * n;
    const int  j = static_cast<int>(chunk / per) * n;
    return {i, j, i + n, j + n};
}

// The vertices whose weights a chunk takes, so that each vertex belongs to one chunk.
GridRegion ownVertices(uint32_t chunk, uint32_t per) {
    GridRegion own = chunkVertices(chunk, per);
    if (chunk % per + 1 < per) --own.i1;
    if (chunk / per + 1 < per) --own.j1;
    return own;
}

GridRegion tileVertices(uint32_t tile, uint32_t tiles) {
    const auto n = static_cast<int>(TerrainSystem::PLANT_TILE);
    const int  i = static_cast<int>(tile % tiles) * n;
    const int  j = static_cast<int>(tile / tiles) * n;
    return {i, j, i + n, j + n};
}

// @p per chunks a side.
template<typename Visit>
void forTiles(uint32_t chunk, uint32_t per, const Visit& visit) {
    const uint32_t tiles = per * TILES_A_CHUNK;
    const uint32_t first = chunk / per * TILES_A_CHUNK * tiles + chunk % per * TILES_A_CHUNK;
    for (uint32_t j = 0; j < TILES_A_CHUNK; ++j) {
        for (uint32_t i = 0; i < TILES_A_CHUNK; ++i) visit(first + j * tiles + i);
    }
}

GridRegion within(const GridRegion& a, const GridRegion& b) {
    return {std::max(a.i0, b.i0), std::max(a.j0, b.j0), std::min(a.i1, b.i1), std::min(a.j1, b.j1)};
}

GridRegion gridOf(uint32_t side) {
    const auto last = static_cast<int>(side) - 1;
    return {0, 0, last, last};
}

glm::ivec2 centerOf(const GridRegion& region) {
    return {(region.i0 + region.i1) / 2, (region.j0 + region.j1) / 2};
}

uint32_t chunkUnder(const GridRegion& region, uint32_t side) {
    const GridRegion on = within(region, gridOf(side));
    if (on.empty()) return TerrainPlantSpace::NONE;
    const uint32_t   per = (side - 1) / TerrainChunks::CELLS;
    const glm::uvec2 at  = glm::min(glm::uvec2(centerOf(on)) / TerrainChunks::CELLS, per - 1);
    return at.y * per + at.x;
}

GridRegion grown(const GridRegion& region, int ring) {
    return {region.i0 - ring, region.j0 - ring, region.i1 + ring, region.j1 + ring};
}

// A key compared only with others made this way.
uint64_t keyOf(const void* data, size_t size, uint64_t seed) {
    const auto* bytes = static_cast<const unsigned char*>(data);
    uint64_t key = seed;
    size_t at = 0;
    for (; at + sizeof(uint64_t) <= size; at += sizeof(uint64_t)) {
        uint64_t word = 0;
        std::memcpy(&word, bytes + at, sizeof(word));
        key = fnv1a64Words(&word, 1, key);
    }
    return fnv1a64Bytes(bytes + at, size - at, key);
}

// @p side cells a side, @p bytes each.
uint64_t regionKey(const void* cells, size_t bytes, uint32_t side, const GridRegion& span, uint64_t seed = FNV1A_OFFSET_BASIS) {
    const GridRegion on = within(span, gridOf(side));
    uint64_t key = seed;
    for (int j = on.j0; j <= on.j1; ++j) {
        const auto* row = static_cast<const unsigned char*>(cells) + (static_cast<size_t>(j) * side + on.i0) * bytes;
        key = keyOf(row, static_cast<size_t>(on.i1 - on.i0 + 1) * bytes, key);
    }
    return key;
}

uint64_t heightKey(const TerrainAsset& terrain, uint32_t chunk, uint32_t per) {
    return regionKey(terrain.heights.data(), sizeof(float), terrain.resolution, grown(chunkVertices(chunk, per), RING));
}

uint64_t weightKey(const TerrainAsset& terrain, const GridRegion& own) {
    return regionKey(terrain.weights.data(), TerrainAsset::WEIGHTS_PER_VERTEX, terrain.resolution, own);
}

uint64_t densityKey(const TerrainAsset& terrain, const GridRegion& tile) {
    uint64_t key = FNV1A_OFFSET_BASIS;
    for (const TerrainFoliage& layer : terrain.foliage) {
        // Its size is keyed too: a layer of another size paints nothing (TerrainPlants::paintIn).
        const size_t cells = layer.density.size();
        key = keyOf(&cells, sizeof(cells), key);
        if (cells == terrain.heights.size()) key = regionKey(layer.density.data(), 1, terrain.resolution, tile, key);
    }
    return key;
}

constexpr uint64_t NO_LAYERS = FNV1A_OFFSET_BASIS;  ///< densityKey of a terrain with none.

void copyRows(std::vector<uint8_t>& rows, const TerrainAsset& terrain, const GridRegion& square) {
    const size_t row    = static_cast<size_t>(terrain.resolution) * TerrainAsset::WEIGHTS_PER_VERTEX;
    const size_t first  = static_cast<size_t>(square.i0) * TerrainAsset::WEIGHTS_PER_VERTEX;
    const size_t across = static_cast<size_t>(square.i1 - square.i0 + 1) * TerrainAsset::WEIGHTS_PER_VERTEX;
    VKM_ASSERT(rows.size() >= static_cast<size_t>(square.j1 + 1) * row, "a terrain's weight map keeps its texels, made in code");
    for (auto j = static_cast<size_t>(square.j0); j <= static_cast<size_t>(square.j1); ++j) {
        std::memcpy(rows.data() + j * row + first, terrain.weights.data() + j * row + first, across);
    }
}

std::string prefixOf(uint64_t serial) {
    return "terrain:" + std::to_string(serial) + ":";
}

// A key of what TerrainPlantLayers::of reads: the terrain, as two may share a version. While it holds, so do the layers.
uint64_t layerInputsOf(const TerrainAsset& terrain, uint64_t meshes) {
    const std::array<uint64_t, 3> read = {terrain.uid(), terrain.version(), meshes};
    return fnv1a64Words(read.data(), read.size());
}

} // namespace

TerrainSystem::TerrainSystem() {
    m_lane.add({*this, &TerrainSystem::nextPage, &TerrainSystem::makePage}, 0, "TerrainSystem/Pages");
    m_lane.add({*this, &TerrainSystem::nextChunk, &TerrainSystem::runChunk}, 1, "TerrainSystem/Chunks");
    m_lane.add({*this, &TerrainSystem::nextTile, &TerrainSystem::runTile}, 2, "TerrainSystem/Tiles");
}

void TerrainSystem::update(FrameContext& ctx) {
    PROFILE_SCOPE("TerrainSystem");
    ResourceManager& resources = ctx.resources;
    if (resources.epoch() != m_epoch) {
        m_made.clear();
        m_frame.placements.clear();
        m_space.clear();
        m_epoch = resources.epoch();
    }

    const uint64_t meshes = resources.revision<MeshAsset>();
    if (meshes != m_meshesLeft) m_meshesMoved = meshes;

    m_planted = followTerrains(ctx);
    releaseGone(resources);
    reshare();

    m_resources = &resources;
    m_covered   = ctx.work.covered();
    ctx.work.run(m_lane);
    m_resources = nullptr;
    if (!m_planted && m_space.draws() == 0) m_space.clear();

    publish(resources);
    ctx.terrain  = &m_frame;
    m_meshesLeft = resources.revision<MeshAsset>();
}

bool TerrainSystem::followTerrains(FrameContext& ctx) {
    ResourceManager& resources = ctx.resources;
    for (auto& [slot, made] : m_made) made.seen = false;
    bool planted = false;
    ctx.scene.forEach<Terrain, Transform>([&](EntityId id, const Terrain& terrain, const Transform& local) {
        if (!terrain.terrain || !resources.isAlive(terrain.terrain)) return;
        Made& made = m_made[id.slot()];
        // A new entity in a gone one's slot keeps its ground only with the same asset, as when a world is played and stopped.
        if (!(made.entity == id) || made.world != ctx.scene.epoch()) {
            if (made.drawn) release(resources, *made.drawn);
            made.drawn.reset();
            if (made.terrain != terrain.terrain) release(resources, made.ground);
            made.entity = id;
            made.world  = ctx.scene.epoch();
        }
        made.seen = true;
        place(made, terrainModel(ctx.scene, id, local), terrain.castShadows, !isHidden(ctx.hidden, id));
        if (made.ground.waitsToShow() && isUploaded(made.ground, ctx.uploads, resources)) show(resources, made);
        const uint32_t under = follow(resources, made, terrain.terrain);
        // A brush's stroke shows at once.
        if (under != NONE) makeChunkNow(resources, made, under);
        // One refused has no ground, and grows nothing.
        planted = planted || (made.ground.resolution > 0 && !made.layers->layers.empty());
    });
    return planted;
}

void TerrainSystem::releaseGone(ResourceManager& resources) {
    for (auto it = m_made.begin(); it != m_made.end();) {
        Made& made = it->second;
        if (made.seen) {
            ++it;
            continue;
        }
        if (made.drawn) release(resources, *made.drawn);
        release(resources, made.ground);
        m_frame.placements[made.placement] = {};
        it                                 = m_made.erase(it);
    }
}

void TerrainSystem::publish(ResourceManager& resources) {
    m_frame.chunks.clear();
    m_frame.owed    = 0;
    m_frame.working = static_cast<uint32_t>(m_chunkTasks.begun.size() + m_tileTasks.begun.size());
    if (m_planted && m_space.wantsPage()) ++m_frame.working;
    for (auto& [slot, made] : m_made) {
        Ground& ground = made.ground;
        if (!ground.repainted.empty()) resources.commit(ground.weightMap, ground.repainted);
        ground.repainted.clear();
        // What it still owes: its chunks, its showing, and its tiles where it has a plant layer.
        const auto unmade  = static_cast<uint32_t>(ground.chunks.size()) - ground.made;
        const bool arrives = !ground.chunks.empty() && !ground.shown;
        m_frame.owed    += unmade + (arrives ? 1u : 0u) + (made.layers->layers.empty() ? 0u : ground.fresh);
        m_frame.working += static_cast<uint32_t>(ground.due.size()) + (ground.shown ? ground.toLook : 0u);
        listChunks(made);
    }
}

void TerrainSystem::place(Made& made, const glm::mat4& model, bool castShadows, bool shown) {
    std::vector<TerrainPlacement>& placements = m_frame.placements;
    if (made.placement == NONE) {
        const auto free = std::find_if(placements.begin(), placements.end(), [](const TerrainPlacement& at) { return !at.entity; });
        made.placement = static_cast<uint32_t>(free - placements.begin());
        if (free == placements.end()) placements.emplace_back();
    }
    TerrainPlacement& at = placements[made.placement];
    const bool same = at.entity == made.entity && at.model == model && at.castShadows == castShadows && at.shown == shown;
    if (!same) at = {made.entity, model, shown, castShadows, ++m_placed};
}

void TerrainSystem::listChunks(const Made& made) {
    const Ground* ground = made.shownGround();
    const TerrainPlacement& placed = m_frame.placements[made.placement];
    if (!ground || !placed.shown) return;
    const float cells = static_cast<float>(TerrainChunks::CELLS);
    for (const Chunk& drawn : ground->chunks) {
        TerrainChunk chunk;
        chunk.entity      = placed.entity;
        chunk.levels      = drawn.levels;
        chunk.material    = ground->material;
        chunk.model       = placed.model;
        chunk.bounds      = Math::transform(placed.model, drawn.bounds);
        chunk.width       = cells * ground->size / static_cast<float>(ground->resolution - 1);
        chunk.castShadows = placed.castShadows;
        m_frame.chunks.push_back(chunk);
    }
}

bool TerrainSystem::isUploaded(Ground& ground, const AssetUploads* uploads, const ResourceManager& resources) {
    if (!uploads) return true;
    const auto held = [&](const MeshHandle& mesh) { return uploads->isUploaded(mesh, resources.get(mesh).version()); };
    for (; ground.uploaded < ground.chunks.size(); ++ground.uploaded) {
        const auto& levels = ground.chunks[ground.uploaded].levels;
        if (!std::all_of(levels.begin(), levels.end(), held)) return false;
    }
    return uploads->isUploaded(ground.weightMap, resources.get(ground.weightMap).version());
}

void TerrainSystem::show(ResourceManager& resources, Made& made) {
    made.ground.shown  = true;
    made.ground.toLook = static_cast<uint32_t>(made.ground.chunks.size());
    if (made.drawn) release(resources, *made.drawn);
    made.drawn.reset();
}

void TerrainSystem::release(ResourceManager& resources, Ground& ground) {
    const auto remove = [&](const auto& handle) {
        if (handle && resources.isAlive(handle)) resources.remove(handle);
    };
    for (Tile& tile : ground.tiles) m_space.free(tile.group);
    for (const Chunk& chunk : ground.chunks) std::for_each(chunk.levels.begin(), chunk.levels.end(), remove);
    remove(ground.weightMap);
    remove(ground.material);
    ground = {};
}

uint32_t TerrainSystem::follow(ResourceManager& resources, Made& made, TerrainHandle handle) {
    // Stays valid while other asset kinds are added below: each kind has its own storage.
    const TerrainAsset& terrain = resources.get(handle);
    const bool relayered = followLayers(resources, made, terrain);
    if (made.terrain == handle && made.version == terrain.version()) return NONE;
    PROFILE_SCOPE("TerrainSystem/Follow");
    Ground& ground = made.ground;
    const TerrainHandle wasOf = std::exchange(made.terrain, handle);
    const uint64_t was = std::exchange(made.version, terrain.version());
    if (const std::string fault = findTerrainFault(terrain); !fault.empty()) {
        // Logged once while it keeps a fault: a refused terrain has no ground.
        if (wasOf != handle || ground.resolution > 0) {
            const char* name = terrain.name().c_str();
            LOG_ERROR("Terrain '%s' cannot be drawn - %s", name, fault.c_str());
        }
        if (made.drawn) release(resources, *made.drawn);
        made.drawn.reset();
        release(resources, ground);
        return NONE;
    }
    if (wasOf != handle || ground.resolution != terrain.resolution || ground.size != terrain.size) {
        beginGround(resources, made, terrain);
        return NONE;
    }
    if (ground.isComplete()) {
        MaterialAsset material = TerrainChunks::material(terrain, ground.weightMap);
        const MaterialAsset& drawn = resources.get(ground.material);
        const bool moved = drawn.layers != material.layers || drawn.layerTiling != material.layerTiling;
        if (moved) resources.swapValue(ground.material, material);
    }

    // The commits' regions first; the whole grid after them when relayered, for the tiles' paint.
    const GridRegion grid = gridOf(terrain.resolution);
    std::vector<GridRegion> regions = terrain.changedSince(was).value_or(std::vector{grid});
    if (relayered) regions.push_back(grid);
    for (const GridRegion& region : regions) queueChunks(ground, region);
    const auto newest = terrain.changedSince(terrain.version() - 1);
    return ground.shown && newest && !newest->empty() ? chunkUnder(newest->back(), terrain.resolution) : NONE;
}

void TerrainSystem::beginGround(ResourceManager& resources, Made& made, const TerrainAsset& terrain) {
    Ground& ground     = made.ground;
    const uint32_t per = TerrainChunks::perSide(terrain.resolution);
    if (ground.shown) made.drawn = std::move(ground);
    else release(resources, ground);
    ground            = {};
    ground.resolution = terrain.resolution;
    ground.size       = terrain.size;
    ground.serial     = ++m_grounds;
    ground.chunks.resize(size_t{per} * per);
    ground.tiles.resize(ground.chunks.size() * TILES_A_CHUNK * TILES_A_CHUNK);
    ground.fresh = static_cast<uint32_t>(ground.tiles.size());
    // Filled as its chunks are made; the room is taken now.
    ground.weights.reserve(terrain.weights.size());
    for (uint32_t c = 0; c < ground.chunks.size(); ++c) ground.due.push_back(c);
}

void TerrainSystem::queueChunks(Ground& ground, const GridRegion& region) {
    const GridRegion grid    = gridOf(ground.resolution);
    const GridRegion changed = within(region, grid);
    if (changed.empty()) return;
    const auto n = static_cast<int>(TerrainChunks::CELLS);
    const int side = grid.i1 / n;
    const glm::ivec2 center = centerOf(changed);
    const GridRegion read = within(grown(changed, RING), grid);
    const auto queued = static_cast<std::ptrdiff_t>(ground.due.size());
    for (int z = std::max((read.j0 + n - 1) / n - 1, 0); z <= std::min(read.j1 / n, side - 1); ++z) {
        for (int x = std::max((read.i0 + n - 1) / n - 1, 0); x <= std::min(read.i1 / n, side - 1); ++x) {
            const auto c     = static_cast<uint32_t>(z * side + x);
            Chunk&     chunk = ground.chunks[c];
            // One that has a task waits for it to land (publishTask).
            if (!chunk.due && !chunk.task) ground.due.push_back(c);
            chunk.due = true;
        }
    }
    const auto from = [&](uint32_t chunk) {
        const GridRegion at = chunkVertices(chunk, static_cast<uint32_t>(side));
        const int64_t    di = at.i0 + n / 2 - center.x;
        const int64_t    dj = at.j0 + n / 2 - center.y;
        return std::pair(di * di + dj * dj, chunk);
    };
    std::sort(ground.due.begin() + queued, ground.due.end(), [&](uint32_t a, uint32_t b) { return from(a) < from(b); });
}

bool TerrainSystem::followLayers(const ResourceManager& resources, Made& made, const TerrainAsset& terrain) {
    const uint64_t inputs = layerInputsOf(terrain, m_meshesMoved);
    if (inputs == made.layersFrom) return false;
    made.layersFrom = inputs;
    auto layers = std::make_shared<const TerrainPlantLayers>(TerrainPlantLayers::of(terrain, resources));
    if (layers->key == made.layers->key) return false;
    made.layers = std::move(layers);
    for (Tile& tile : made.ground.tiles) tile.grownAt = STALE;
    made.ground.toLook = static_cast<uint32_t>(made.ground.chunks.size());
    return true;
}

void TerrainSystem::makeChunkNow(ResourceManager& resources, Made& made, uint32_t chunk) {
    // A chunk with a task is not in Ground::due.
    std::deque<uint32_t>& due = made.ground.due;
    due.erase(std::remove(due.begin(), due.end(), chunk), due.end());
    if (const std::shared_ptr<Task> task = beginChunk(resources, made, chunk)) {
        make(*task);
        publishTask(resources, *task);
    }
}

std::shared_ptr<TerrainSystem::Task> TerrainSystem::beginChunk(
    ResourceManager& resources,
    Made& made,
    uint32_t at
) {
    const TerrainAsset& terrain = resources.get(made.terrain);
    Ground& ground = made.ground;
    Chunk& chunk = ground.chunks[at];
    const uint32_t per = TerrainChunks::perSide(terrain.resolution);

    const bool anew = !chunk.levels[0];
    const GridRegion own = ownVertices(at, per);
    const uint64_t weights = weightKey(terrain, own);
    if (anew || weights != chunk.weightKey) copyWeights(resources, ground, terrain, own);
    chunk.weightKey = weights;
    bool painted = false;
    forTiles(at, per, [&](uint32_t tile) { painted = readTile(ground, terrain, tile) || painted; });
    if (painted && ground.shown) reshare();

    chunk.due = false;
    return assignTask(made, terrain, at, heightKey(terrain, at, per));
}

std::shared_ptr<TerrainSystem::Task> TerrainSystem::assignTask(
    Made& made,
    const TerrainAsset& terrain,
    uint32_t at,
    uint64_t heights
) {
    const Ground& ground = made.ground;
    Chunk& chunk = made.ground.chunks[at];
    const uint32_t per = TerrainChunks::perSide(terrain.resolution);
    chunk.task = nullptr;
    const bool levels = !chunk.levels[0] || heights != chunk.heightKey;
    std::vector<Grown> tiles = ground.shown ? tilesToGrow(made, at) : std::vector<Grown>{};
    if (!levels && tiles.empty()) return nullptr;

    auto task = std::make_shared<Task>();
    task->slot      = made.entity.slot();
    task->ground    = ground.serial;
    task->chunk     = at;
    task->heightKey = heights;
    task->window    = TerrainWindow::of(terrain, grown(chunkVertices(at, per), RING));
    task->layers    = made.layers;
    task->tiles     = std::move(tiles);
    if (levels) task->levels.resize(TerrainChunks::LEVELS);
    chunk.task = task.get();
    return task;
}

std::vector<TerrainSystem::Grown> TerrainSystem::tilesToGrow(Made& made, uint32_t chunk) {
    Ground& ground = made.ground;
    std::vector<Grown> tiles;
    forTiles(chunk, TerrainChunks::perSide(ground.resolution), [&](uint32_t at) {
        Tile& tile = ground.tiles[at];
        const Asked asked = demandOf(made, tile);
        if (asked.held) {
            if (std::exchange(tile.fresh, false)) --ground.fresh;
            return;
        }
        if (asked.share < m_share && !std::exchange(ground.thinned, true)) {
            LOG_WARNING(
                "A terrain's plant layers ask more than the %zu draws a tile of %u squares a side makes: "
                "such a tile grows that many",
                MAX_TILE_DRAWS,
                PLANT_TILE
            );
        }
        tiles.push_back({at, asked.share, {}});
    });
    return tiles;
}

void TerrainSystem::make(Task& task) {
    const TerrainWindow& window = task.window;
    const uint32_t per = TerrainChunks::perSide(window.resolution);
    uint32_t level = 0;
    for (MeshAsset& mesh : task.levels) {
        mesh = TerrainChunks::build(window, task.chunk % per, task.chunk / per, level++);
    }
    for (Grown& tile : task.tiles) {
        const GridRegion on = tileVertices(tile.tile, per * TILES_A_CHUNK);
        TerrainPlants::grow(window, tile.share, on.i0, on.i1, on.j0, on.j1, tile.plants);
    }
}

void TerrainSystem::start(Tasks& tasks, std::shared_ptr<Task> task) {
    tasks.begun.push_back(task);
    Platform::addTask([task = std::move(task)] {
        PROFILE_SCOPE("TerrainSystem/Make");
        // Ends even when it throws, as a world coming up waits for it.
        try {
            make(*task);
        } catch (const std::exception& e) {
            LOG_ERROR("A chunk of a terrain could not be made: %s", e.what());
        }
        task->done.store(true, std::memory_order_release);
    });
}

std::optional<FrameJob::Piece> TerrainSystem::nextPublish(Tasks& tasks) {
    tasks.landed = !tasks.begun.empty() && tasks.begun.front()->done.load(std::memory_order_acquire);
    if (!tasks.landed) return std::nullopt;
    return FrameJob::Piece{PUBLISH, tasks.begun.front()->units(), false};
}

uint64_t TerrainSystem::publishOldest(Tasks& tasks) {
    const std::shared_ptr<Task> task = std::move(tasks.begun.front());
    tasks.begun.pop_front();
    publishTask(*m_resources, *task);
    return task->units();
}

void TerrainSystem::publishTask(ResourceManager& resources, Task& task) {
    const auto it = m_made.find(task.slot);
    // Its ground may be gone, or another begun.
    if (it == m_made.end() || it->second.ground.serial != task.ground) {
        ++m_frame.dropped;
        return;
    }
    Made&   made   = it->second;
    Ground& ground = made.ground;
    Chunk&  chunk  = ground.chunks[task.chunk];
    // Made on the frame's thread since, so what is drawn is newer.
    if (chunk.task != &task) return;
    chunk.task = nullptr;
    if (!task.levels.empty()) placeLevels(resources, made, task);
    completeIfMade(resources, made);
    for (const Grown& grown : task.tiles) listTile(made, task, grown);
    // The share or the layers may have changed while the task ran, or the ground shown, and lookAt() passed the chunk over meanwhile.
    if (chunk.due) {
        ground.due.push_back(task.chunk);
    } else if (ground.shown && !tilesToGrow(made, task.chunk).empty()) {
        ground.toLook = static_cast<uint32_t>(ground.chunks.size());
    }
}

void TerrainSystem::placeLevels(ResourceManager& resources, Made& made, Task& task) {
    Ground& ground = made.ground;
    Chunk& chunk = ground.chunks[task.chunk];
    const bool anew = !chunk.levels[0];
    const uint32_t per = TerrainChunks::perSide(ground.resolution);
    const std::string name = prefixOf(ground.serial) + "chunk" + std::to_string(task.chunk % per) + "_"
        + std::to_string(task.chunk / per) + "_";
    for (uint32_t level = 0; level < TerrainChunks::LEVELS; ++level) {
        MeshAsset& mesh = task.levels[level];
        // Every level lays out the chunk's lightmap alike, so all read the one baked for the finest.
        mesh.chartsOf = name + "0";
        if (level == 0) chunk.bounds = mesh.bounds;
        if (chunk.levels[level]) resources.swapValue(chunk.levels[level], mesh);
        else chunk.levels[level] = resources.addPrivate(std::move(mesh), name + std::to_string(level));
    }
    chunk.heightKey = task.heightKey;
    ground.made += anew ? 1 : 0;
}

void TerrainSystem::completeIfMade(ResourceManager& resources, Made& made) {
    Ground& ground = made.ground;
    if (ground.isComplete() || ground.made < ground.chunks.size()) return;
    ground.weightMap = resources.addPrivate(
        TerrainChunks::weightMap(ground.resolution, std::exchange(ground.weights, {})),
        prefixOf(ground.serial) + "weights"
    );
    ground.material = resources.addPrivate(
        TerrainChunks::material(resources.get(made.terrain), ground.weightMap),
        prefixOf(ground.serial) + "material"
    );
}

void TerrainSystem::listTile(Made& made, const Task& task, const Grown& grown) {
    Tile& tile = made.ground.tiles[grown.tile];
    // Other tiles may still hold plants grown at an older, larger share. A tile that would take them all past twice MAX_PLANT_DRAWS waits until those are thinned.
    const size_t held   = tile.group == NONE ? 0 : m_frame.plantGroups[tile.group].count;
    const size_t draws  = task.layers->drawsOf(grown.plants);
    const size_t others = m_space.draws() - held;
    const bool   waits  = draws > held && others + draws > 2 * TerrainPlants::MAX_PLANT_DRAWS;
    if (waits || !m_space.list(tile.group, made.placement, *task.layers, grown.plants)) {
        // Its plants would stand on the ground of before.
        if (!task.levels.empty()) m_space.free(tile.group);
        return;
    }
    tile.grownAt = task.layers == made.layers ? grown.share : STALE;
    if (std::exchange(tile.fresh, false)) --made.ground.fresh;
}

uint64_t TerrainSystem::lookAt(ResourceManager& resources, Made& made, uint64_t most) {
    const TerrainAsset& terrain = resources.get(made.terrain);
    Ground& ground = made.ground;
    const auto all = static_cast<uint32_t>(ground.chunks.size());
    uint64_t looked = 0;
    while (looked < most && ground.toLook > 0) {
        const uint32_t at  = ground.next;
        const Chunk& chunk = ground.chunks[at];
        ground.next = (at + 1) % all;
        --ground.toLook;
        ++looked;
        // A due chunk's tiles are read with it; a chunk with a task, when the task lands (publishTask).
        if (chunk.due || chunk.task) continue;
        if (std::shared_ptr<Task> task = assignTask(made, terrain, at, chunk.heightKey)) {
            start(m_tileTasks, std::move(task));
            break;
        }
    }
    return looked;
}

void TerrainSystem::copyWeights(
    ResourceManager& resources,
    Ground& ground,
    const TerrainAsset& terrain,
    const GridRegion& square
) {
    if (ground.isComplete()) {
        copyRows(resources.edit(ground.weightMap).pixelData, terrain, square);
        addApart(ground.repainted, square);
        return;
    }
    const size_t rows = static_cast<size_t>(square.j1 + 1) * terrain.resolution * TerrainAsset::WEIGHTS_PER_VERTEX;
    if (ground.weights.size() < rows) ground.weights.resize(rows);
    copyRows(ground.weights, terrain, square);
}

bool TerrainSystem::readTile(Ground& ground, const TerrainAsset& terrain, uint32_t at) {
    if (terrain.foliage.empty() && ground.tiles[at].densityKey == NO_LAYERS) return false;
    Tile& tile = ground.tiles[at];
    const GridRegion on = tileVertices(at, TerrainChunks::perSide(terrain.resolution) * TILES_A_CHUNK);
    const uint64_t heights   = regionKey(terrain.heights.data(), sizeof(float), terrain.resolution, on);
    const uint64_t densities = densityKey(terrain, on);
    if (heights != tile.heightKey || densities != tile.densityKey) tile.grownAt = STALE;
    tile.heightKey = heights;
    if (densities == tile.densityKey) return false;
    tile.densityKey = densities;
    for (size_t layer = 0; layer < tile.paint.size(); ++layer) {
        const uint64_t paint = layer < terrain.foliage.size()
            ? TerrainPlants::paintIn(terrain, layer, on.i0, on.i1, on.j0, on.j1)
            : 0;
        ground.paint[layer] = ground.paint[layer] - tile.paint[layer] + paint;
        tile.paint[layer]   = static_cast<uint16_t>(paint);
    }
    return true;
}

void TerrainSystem::reshare() {
    double asked = 0.0;
    for (auto& [slot, made] : m_made) {
        if (made.ground.shown) made.ground.ask = made.layers->drawsAt(made.ground.paint);
        if (const Ground* ground = made.shownGround()) asked += ground->ask;
    }
    const auto most = static_cast<double>(TerrainPlants::MAX_PLANT_DRAWS);
    m_space.expect(static_cast<size_t>(asked < most ? std::ceil(asked) : most));
    const float share = TerrainPlants::shareOf(asked);
    if (share == m_share) return;
    if (m_share == 1.0f) {
        LOG_WARNING(
            "The terrains' plant layers ask more than the %zu draws every terrain's plants make together: "
            "each square grows %.1f%% of its ask",
            TerrainPlants::MAX_PLANT_DRAWS,
            100.0 * share
        );
    }
    m_share = share;
    for (auto& [slot, made] : m_made) made.ground.toLook = static_cast<uint32_t>(made.ground.chunks.size());
}

TerrainSystem::Asked TerrainSystem::demandOf(const Made& made, const Tile& tile) const {
    const double ask = made.layers->drawsAt(tile.paint);
    if (ask <= 0.0) return {1.0f, tile.group == NONE};
    const auto  most  = static_cast<double>(MAX_TILE_DRAWS);
    const float share = ask * m_share > most ? static_cast<float>(most / ask) : m_share;
    return {share, tile.grownAt == share};
}

TerrainSystem::Made* TerrainSystem::nextInTurn(uint32_t turn, bool (Ground::*has)() const) {
    auto at = m_made.upper_bound(turn);
    for (size_t k = 0; k < m_made.size(); ++k, ++at) {
        if (at == m_made.end()) at = m_made.begin();
        if ((at->second.ground.*has)()) return &at->second;
    }
    return nullptr;
}

std::optional<FrameJob::Piece> TerrainSystem::nextPage() {
    if (!m_planted || !m_space.wantsPage()) return std::nullopt;
    return FrameJob::Piece{};
}

uint64_t TerrainSystem::makePage(uint64_t) {
    m_space.makePage();
    return 1;
}

std::optional<FrameJob::Piece> TerrainSystem::nextChunk() {
    if (const std::optional<FrameJob::Piece> publish = nextPublish(m_chunkTasks)) return publish;
    if (!hasRoom(m_chunkTasks)) return std::nullopt;
    if (!nextInTurn(m_chunkTurn, &Ground::beginsChunks)) return std::nullopt;
    return FrameJob::Piece{BEGIN};
}

uint64_t TerrainSystem::runChunk(uint64_t) {
    if (m_chunkTasks.landed) return publishOldest(m_chunkTasks);
    Made& made = *nextInTurn(m_chunkTurn, &Ground::beginsChunks);
    m_chunkTurn = made.entity.slot();
    const uint32_t chunk = made.ground.due.front();
    made.ground.due.pop_front();
    std::shared_ptr<Task> task = beginChunk(*m_resources, made, chunk);
    if (task) start(m_chunkTasks, std::move(task));
    return 1;
}

std::optional<FrameJob::Piece> TerrainSystem::nextTile() {
    if (const std::optional<FrameJob::Piece> publish = nextPublish(m_tileTasks)) return publish;
    // A tile asking more than it holds would wait on room the pages job makes first.
    if (m_planted && m_space.wantsPage()) return std::nullopt;
    if (!hasRoom(m_tileTasks)) return std::nullopt;
    if (!nextInTurn(m_tileTurn, &Ground::looksAtTiles)) return std::nullopt;
    return FrameJob::Piece{BEGIN};
}

uint64_t TerrainSystem::runTile(uint64_t most) {
    if (m_tileTasks.landed) return publishOldest(m_tileTasks);
    Made& made = *nextInTurn(m_tileTurn, &Ground::looksAtTiles);
    m_tileTurn = made.entity.slot();
    return lookAt(*m_resources, made, most);
}

bool TerrainSystem::hasRoom(const Tasks& tasks) const {
    return m_covered || tasks.begun.size() < std::max<size_t>(Platform::workerCount(), 1);
}

} // namespace Vkm::Engine
