#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/terrain_frame.h"
#include "core/frame_job.h"
#include "core/system.h"
#include "ecs/entity.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/asset/texture_asset.h"
#include "system/terrain/terrain_chunks.h"
#include "system/terrain/terrain_plant_layers.h"
#include "system/terrain/terrain_plant_space.h"
#include "system/terrain/terrain_plants.h"
#include "system/terrain/terrain_window.h"

namespace Vkm::Engine {

class AssetUploads;
class Scene;

/**
 * @brief Makes each Terrain's chunk meshes, weight map, layered material and plants from its asset, and publishes them as FrameProducts::terrain.
 *
 * What it makes is private (ResourceManager::addPrivate). A ground shows once all of it is made and uploaded, and then follows its asset's commits. The chunk under the newest stroke is made in the stroke's frame; the rest is work ahead of need, made by pool tasks (docs/terrain/inside.md).
 *
 * Runs after HierarchySystem, so a parented terrain lies where its parent is this frame.
 */
class TerrainSystem : public System {
    public:
        static constexpr uint32_t PLANT_TILE = 8;  ///< Grid squares a side of a tile, whose plants are grown and listed together as one TerrainFrame::plantGroups entry.

        static constexpr size_t MAX_TILE_DRAWS = 2048;  ///< The most draws a tile's plants make, give or take a square's chance at a fraction of a plant. A tile that asks more is thinned to it.

    public:
        TerrainSystem();
        ~TerrainSystem() override = default;

        TerrainSystem(const TerrainSystem& other) = delete;
        TerrainSystem& operator=(const TerrainSystem& other) = delete;

        TerrainSystem(TerrainSystem && other) = delete;
        TerrainSystem& operator=(TerrainSystem && other) = delete;

    public:
        void update(FrameContext& ctx) override;

    private:
        static constexpr uint32_t NONE  = TerrainPlantSpace::NONE;  ///< No group, placement or chunk.
        static constexpr float    STALE = -1.0f;                    ///< Tile::grownAt of a tile whose plants are not what its asset grows.

        struct Task;

        using Layers = std::shared_ptr<const TerrainPlantLayers>;  ///< Shared with the tasks, so replaced, never written.

        /// PLANT_TILE grid squares a side, whose plants are grown and listed together.
        struct Tile {
            uint64_t heightKey  = 0;                                  ///< Of the heights under it, as last read.
            uint64_t densityKey = 0;                                  ///< Of the densities paint was summed from.
            std::array<uint16_t, TerrainAsset::MAX_FOLIAGE> paint{};  ///< Each layer's paint over its squares (TerrainPlants::paintIn).
            float    grownAt    = STALE;                              ///< The share of its ask its plants were grown at.
            uint32_t group      = NONE;                               ///< Index into TerrainFrame::plantGroups; NONE while it has no plants.
            bool     fresh      = true;                               ///< Its plants were never grown (Ground::fresh).
        };

        /// What one chunk is drawn from.
        struct Chunk {
            std::array<MeshHandle, TerrainChunks::LEVELS> levels{};  ///< Finest first; none before it is made.
            Math::AABB  bounds;                                      ///< In the terrain's space.
            uint64_t    heightKey = 0;                               ///< Of the heights its levels are made from.
            uint64_t    weightKey = 0;                               ///< Of its own vertices' weights, as the weight map has them.
            const Task* task      = nullptr;                         ///< Its one task; null while it has none. Compared, never read through.
            bool        due       = true;                            ///< Its asset may have changed since it was last read. It waits in Ground::due, or goes there once its task lands.
        };

        /// What a terrain is drawn from, made of its asset at one grid and let go whole.
        struct Ground {
            uint32_t                resolution = 0;                   ///< Grid vertices a side; 0 for no ground.
            float                   size       = 0.0f;                ///< Meters a side.
            uint64_t                serial     = 0;                   ///< Counts the grounds begun, from 1. Names its assets, and tells a task which ground it is for.
            std::vector<Chunk>      chunks;
            std::vector<Tile>       tiles;
            std::deque<uint32_t>    due;                              ///< Due chunks without a task, in the order they are read.
            uint32_t                made       = 0;                   ///< Chunks that have their levels.
            std::vector<uint8_t>    weights;                          ///< The weight map's texels, gathered as the chunks are read, until the map is made.
            TextureHandle           weightMap;                        ///< Made once every chunk is.
            MaterialHandle          material;                         ///< Made with the weight map.
            std::vector<GridRegion> repainted;                        ///< The weight map's regions written this frame (addApart), committed as one change.
            uint32_t                uploaded   = 0;                   ///< While it waits to show: how many chunks, from the first, the backend holds every level of.
            bool                    shown      = false;
            std::array<uint64_t, TerrainAsset::MAX_FOLIAGE> paint{};  ///< Each layer's paint over all its tiles.
            double                  ask        = 0.0;                 ///< The draws its paint asks.
            uint32_t                fresh      = 0;                   ///< Tiles whose plants were never grown.
            uint32_t                next       = 0;                   ///< The chunk whose tiles are looked at next.
            uint32_t                toLook     = 0;                   ///< Chunks from next on whose tiles are still to be looked at. Any other chunk's tiles are as asked, or wait for the chunk to be read or its task to land.
            bool                    thinned    = false;               ///< A tile asked past MAX_TILE_DRAWS, and the log said so.

            /// Whether everything it is drawn from is made.
            bool isComplete() const { return static_cast<bool>(weightMap); }

            /**
             * @brief Whether it is made and not shown yet.
             *
             * No task of it begins meanwhile, so its uploads end.
             */
            bool waitsToShow() const { return isComplete() && !shown; }

            /// Whether a chunk of it is to begin: one is due, and the ground does not wait to show.
            bool beginsChunks() const { return !due.empty() && !waitsToShow(); }

            /**
             * @brief Whether tiles of it are to be looked at.
             *
             * Only a ground that shows has plants.
             */
            bool looksAtTiles() const { return shown && toLook > 0; }
        };

        /// A terrain entity and what its asset was made into.
        struct Made {
            EntityId              entity;
            uint64_t              world      = 0;                                             ///< The Scene::epoch of entity, as a later world may reuse its id.
            TerrainHandle         terrain;
            uint64_t              version    = 0;                                             ///< The asset's, as ground followed it.
            Layers                layers     = std::make_shared<const TerrainPlantLayers>();  ///< The asset's.
            uint64_t              layersFrom = 0;                                             ///< What layers was read from (layerInputsOf).
            Ground                ground;                                                     ///< Of the asset as it is now.
            std::optional<Ground> drawn;                                                      ///< The ground before it, drawn until ground shows.
            uint32_t              placement  = NONE;                                          ///< Index into TerrainFrame::placements.
            bool                  seen       = false;                                         ///< The scene has it this frame.

            /// The ground the frame draws; null while it draws none.
            const Ground* shownGround() const { return drawn ? &*drawn : ground.shown ? &ground : nullptr; }
        };

        /// What a tile's paint asks of it now.
        struct Asked {
            float share;  ///< The share of its ask it is to grow: every square's (m_share), or less where the tile would pass MAX_TILE_DRAWS.
            bool  held;   ///< Its plants were grown at this share, or it asks none and has none.
        };

        /// A tile whose plants a task grows.
        struct Grown {
            uint32_t                          tile  = 0;
            float                             share = 0.0f;  ///< Of its ask, as demandOf said when the task began.
            std::vector<TerrainPlants::Plant> plants;
        };

        /**
         * @brief What a chunk lacks, made on the thread pool: its levels, its tiles' plants, or both.
         *
         * Shared with the pool, so a task that outlives the system still has it to write into.
         */
        struct Task {
            uint32_t               slot      = 0;  ///< Its terrain's key in m_made.
            uint64_t               ground    = 0;  ///< Ground::serial of the ground it is for.
            uint32_t               chunk     = 0;
            uint64_t               heightKey = 0;  ///< Of the heights it makes the levels from.
            TerrainWindow          window;         ///< The terrain about the chunk as the task began.
            Layers                 layers;         ///< The terrain's plant layers as the task began.
            std::vector<MeshAsset> levels;         ///< The chunk's, finest first; empty where those drawn are of these heights.
            std::vector<Grown>     tiles;
            std::atomic<bool>      done{false};    ///< All of it is made.

            /// The units publishing it counts: one a plant, and one for the rest.
            uint64_t units() const {
                uint64_t plants = 0;
                for (const Grown& tile : tiles) plants += tile.plants.size();
                return plants + 1;
            }
        };

        /// The tasks one job has begun and not yet published, oldest first, as they are published.
        struct Tasks {
            std::deque<std::shared_ptr<Task>> begun;
            bool                              landed = false;  ///< next() found the oldest done, so run() publishes it. One done in between waits for the next piece.
        };

        static constexpr uint8_t PUBLISH = 0;  ///< The meter of a piece that publishes a task, in Task::units.
        static constexpr uint8_t BEGIN   = 1;  ///< The meter of a piece that begins work, in chunks read or whose tiles are looked at.

    private:
        /**
         * @brief Follows every terrain of the scene, and makes the chunk under a brush at once.
         *
         * @return Whether a terrain has a plant layer.
         */
        bool followTerrains(FrameContext& ctx);

        /// Releases each terrain the scene no longer has.
        void releaseGone(ResourceManager& resources);

        /// Commits each weight map's changes, counts the work left, and lists every terrain's chunks for the frame.
        void publish(ResourceManager& resources);

        /**
         * @brief Follows @p made's asset: another grid or asset begins another ground, and a commit makes due the chunks it may have changed.
         *
         * A commit that changed the plant layers, or did not say where it changed (Resource::changedSince), makes every chunk due. An asset with a fault (findTerrainFault) has no ground, and the log says why.
         *
         * @param resources Where the asset is, and what is made of it.
         * @param made      The terrain.
         * @param handle    Its asset, alive.
         * @return The due chunk a shown terrain makes this frame: the one under the center of the newest commit's last region. NONE when that commit named no place on the grid.
         */
        uint32_t follow(ResourceManager& resources, Made& made, TerrainHandle handle);

        /**
         * @brief Begins a ground for @p terrain, every chunk due.
         *
         * A ground that shows is kept as Made::drawn until the new one does.
         */
        void beginGround(ResourceManager& resources, Made& made, const TerrainAsset& terrain);

        /**
         * @brief Makes due @p ground's chunks that read a vertex of @p region.
         *
         * Those without a task join Ground::due, nearest the region's center first.
         */
        static void queueChunks(Ground& ground, const GridRegion& region);

        /**
         * @brief Reads @p made's plant layers again where their inputs changed.
         *
         * @return Whether they changed, which makes every tile's plants stale.
         */
        bool followLayers(const ResourceManager& resources, Made& made, const TerrainAsset& terrain);

        /**
         * @brief Makes due chunk @p chunk of @p made on the frame's thread, and publishes it.
         *
         * A task it had is dropped.
         */
        void makeChunkNow(ResourceManager& resources, Made& made, uint32_t chunk);

        /**
         * @brief Reads chunk @p chunk of @p made, its weights, heights and tiles, and assigns it the task that makes what it lacks.
         *
         * @param resources Where the asset is, and what is made of it.
         * @param made      The terrain.
         * @param chunk     The chunk, due and out of Ground::due.
         * @return Its task (assignTask), to be run and published.
         */
        std::shared_ptr<Task> beginChunk(ResourceManager& resources, Made& made, uint32_t chunk);

        /**
         * @brief Assigns chunk @p chunk of @p made the task that makes what it lacks: levels not of its current heights, and, once its ground shows, plants of tiles not as asked.
         *
         * @param made    The terrain.
         * @param terrain Its asset.
         * @param chunk   The chunk, no longer due. A task it had is dropped.
         * @param heights The key of its current heights.
         * @return The task to run and publish, or null when the chunk lacks nothing.
         */
        std::shared_ptr<Task> assignTask(Made& made, const TerrainAsset& terrain, uint32_t chunk, uint64_t heights);

        /// The tiles of chunk @p chunk whose plants are not as asked, for a task to grow.
        std::vector<Grown> tilesToGrow(Made& made, uint32_t chunk);

        /// Makes what @p task asks, on any thread.
        static void make(Task& task);

        /// Begins @p task on the thread pool, as the last of @p tasks.
        static void start(Tasks& tasks, std::shared_ptr<Task> task);

        /// The piece that publishes the oldest of @p tasks; none while it is not done.
        static std::optional<FrameJob::Piece> nextPublish(Tasks& tasks);

        /**
         * @brief Publishes the oldest of @p tasks, which is done.
         *
         * @return The units it took.
         */
        uint64_t publishOldest(Tasks& tasks);

        /// Gives @p task's chunk all the levels and plants it made, or none when the chunk has another task by now.
        void publishTask(ResourceManager& resources, Task& task);

        /// Gives @p made's chunk the levels @p task made, in the meshes it has.
        void placeLevels(ResourceManager& resources, Made& made, Task& task);

        /// Makes @p made's weight map and material once every chunk has its levels.
        void completeIfMade(ResourceManager& resources, Made& made);

        /**
         * @brief Lists the plants of @p grown in place of its tile's.
         *
         * Without room the tile keeps its own, or has none when the task moved the ground under them.
         */
        void listTile(Made& made, const Task& task, const Grown& grown);

        /**
         * @brief Looks at the tiles of at most @p most of @p made's chunks from Ground::next on, until one needs growing, and begins its task.
         *
         * @return How many chunks it looked at.
         */
        uint64_t lookAt(ResourceManager& resources, Made& made, uint64_t most);

        /// Copies @p terrain's weights of @p square, a chunk's own vertices, into the weight map, or into Ground::weights until it is made.
        static void copyWeights(
            ResourceManager& resources,
            Ground& ground,
            const TerrainAsset& terrain,
            const GridRegion& square
        );

        /**
         * @brief Reads tile @p tile from @p terrain.
         *
         * Its plants go stale where its heights or densities changed.
         *
         * @return Whether its paint changed.
         */
        static bool readTile(Ground& ground, const TerrainAsset& terrain, uint32_t tile);

        /**
         * @brief Whether the backend holds @p ground's weight map and every mesh as they are now, going on from Ground::uploaded.
         *
         * True when nothing draws (@p uploads null).
         */
        static bool isUploaded(Ground& ground, const AssetUploads* uploads, const ResourceManager& resources);

        /// Shows @p made's ground from this frame on, and releases the one drawn before.
        void show(ResourceManager& resources, Made& made);

        /// What @p tile of @p made is asked now.
        Asked demandOf(const Made& made, const Tile& tile) const;

        /**
         * @brief Sets the share of its ask every square grows (TerrainPlants::shareOf), and has the plants' space made for what they ask together.
         *
         * When the share changes, every tile is looked at again.
         */
        void reshare();

        /// Writes where @p made lies this frame into its placement.
        void place(Made& made, const glm::mat4& model, bool castShadows, bool shown);

        /// Lists @p made's chunks for the cull.
        void listChunks(const Made& made);

        /// Releases what @p ground was made into, and its plants.
        void release(ResourceManager& resources, Ground& ground);

        /// The first terrain after slot @p turn, going round, whose ground has work by @p has; null for none.
        Made* nextInTurn(uint32_t turn, bool (Ground::*has)() const);

        /// The pages job's next piece: a page of the plants' space, while one is wanted.
        std::optional<FrameJob::Piece> nextPage();

        /// Makes a page of the plants' space.
        uint64_t makePage(uint64_t most);

        /// The chunks job's next piece: its oldest task to publish, else a due chunk to begin while it has room (hasRoom).
        std::optional<FrameJob::Piece> nextChunk();

        /// Publishes the oldest chunk made, or begins the next due chunk, as nextChunk() named.
        uint64_t runChunk(uint64_t most);

        /// The tiles job's next piece: its oldest task to publish, else tiles to look at while it has room and the plants' space has its pages.
        std::optional<FrameJob::Piece> nextTile();

        /// Publishes the oldest tiles grown, or looks at the next terrain's tiles, as nextTile() named.
        uint64_t runTile(uint64_t most);

        /**
         * @brief Whether a job may begin another task beside those of @p tasks that are unpublished.
         *
         * In play it has room for a task on each of the pool's workers, at least one. Under the cover it has room for all of them, so that no worker stands still until the next frame. Each job has its own room, so one never holds back the other.
         */
        bool hasRoom(const Tasks& tasks) const;

    private:
        std::map<uint32_t, Made>  m_made;                   ///< By terrain entity slot.
        uint64_t                  m_epoch       = 0;        ///< The asset graph m_made's handles are in.
        TerrainFrame              m_frame;
        TerrainPlantSpace         m_space{m_frame};
        uint64_t                  m_grounds     = 0;        ///< Grounds begun: the last Ground::serial given.
        uint64_t                  m_placed      = 0;        ///< The last TerrainPlacement::revision given.
        float                     m_share       = 1.0f;     ///< The share of its ask every square grows.
        uint32_t                  m_chunkTurn   = 0;        ///< The slot of the terrain whose chunk was begun last.
        uint32_t                  m_tileTurn    = 0;        ///< The slot of the terrain whose tiles were looked at last.
        uint64_t                  m_meshesLeft  = 0;        ///< ResourceManager::revision of the meshes after this system's last frame.
        uint64_t                  m_meshesMoved = 0;        ///< The meshes' revision when anything else last changed one. The plant layers are read again when it moves.
        bool                      m_planted     = false;    ///< A terrain has a plant layer this frame.
        bool                      m_covered     = false;    ///< Whether the cover hides this frame (FrameWork::covered).
        ResourceManager*          m_resources   = nullptr;  ///< The frame's, while its lane runs.

        Tasks                     m_chunkTasks;  ///< The chunks job's.
        Tasks                     m_tileTasks;   ///< The tiles job's.

        FrameLane                 m_lane;  ///< Runs the pages, the chunks, then the tiles.
};

} // namespace Vkm::Engine
