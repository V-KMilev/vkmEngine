#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "base/container/paged_array.h"
#include "base/math/aabb.h"
#include "ecs/entity.h"
#include "resource/asset/material_asset.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"

namespace Vkm::Engine {

// How a terrain is cut into chunks, and the level of one the eye sees; the rest of TerrainChunks is the terrain system's.
namespace TerrainChunks {

inline constexpr uint32_t CELLS = 32;  ///< Grid squares a chunk spans a side at its finest level.
inline constexpr uint32_t LEVELS = 4;  ///< The k-th takes every 2^k-th vertex.
inline constexpr float REACH = 1.5f;  ///< Chunk widths from the eye within which a chunk takes its finest level.

/**
 * @brief The level a chunk takes at @p distance from the eye.
 *
 * Each level reaches twice as far as the one before.
 *
 * @param distance   Meters from the eye to the chunk's box.
 * @param chunkWidth Meters a chunk spans.
 * @return The level, below LEVELS.
 */
uint32_t levelAt(float distance, float chunkWidth);

/**
 * @brief The distance from the eye past which a chunk takes level @p level.
 *
 * @param level      A level past the finest, below LEVELS.
 * @param chunkWidth Meters a chunk spans.
 * @return Meters.
 */
float levelFrom(uint32_t level, float chunkWidth);

} // namespace TerrainChunks

/**
 * @brief One chunk of a terrain: its levels' meshes and where it lies, for the cull.
 */
struct TerrainChunk {
    EntityId                                      entity;              ///< The terrain's.
    std::array<MeshHandle, TerrainChunks::LEVELS> levels;              ///< Finest first.
    MaterialHandle                                material;            ///< The terrain's layered one.
    glm::mat4                                     model{1.0f};
    Math::AABB                                    bounds;              ///< World, its skirt included.
    float                                         width       = 0.0f;  ///< Meters.
    bool                                          castShadows = true;
};

/**
 * @brief One part of one plant a terrain grows, in the terrain's own space, which its TerrainPlacement places in the world.
 */
struct TerrainPlantDraw {
    MeshHandle     mesh;
    MaterialHandle material;
    glm::mat4      model{1.0f};          ///< In its terrain.
    Math::AABB     bounds;               ///< In its terrain.
    float          maxDistance = 0.0f;   ///< Meters from the eye past which it is not drawn.
    float          sway        = 0.0f;   ///< Its material's (MaterialAsset::sway).
    bool           castShadows = false;  ///< Its layer's; it casts only where its terrain does too.

    std::array<MeshHandle, PLANT_LEVELS> levels{};     ///< Its mesh's coarser levels that are drawn, near to far.
    std::array<float, PLANT_LEVELS>      levelFrom{};  ///< Meters from the eye past which each is drawn.

    /**
     * @brief The mesh it draws from @p distance away.
     *
     * @param distance Meters from the eye.
     * @return Its coarsest level past its reach, or its own mesh.
     */
    const MeshHandle& meshAt(float distance) const {
        for (size_t level = PLANT_LEVELS; level-- > 0;) {
            if (levels[level] && distance >= levelFrom[level]) return levels[level];
        }
        return mesh;
    }
};

/**
 * @brief Where one terrain whose plants are listed lies this frame, and whether it shows.
 *
 * Each of its plant groups names it.
 */
struct TerrainPlacement {
    EntityId  entity;              ///< The terrain's.
    glm::mat4 model{1.0f};         ///< Its plants' space to the world, this frame.
    bool      shown       = true;  ///< Not hidden (HiddenSet). A hidden terrain's groups stay listed, and the cull draws none of them.
    bool      castShadows = true;  ///< Its Terrain's.
    uint64_t  revision    = 0;     ///< Moves each time its entity, model, shown or castShadows does.
};

/**
 * @brief The plants of one tile of a terrain (TerrainSystem::PLANT_TILE), a run of TerrainFrame::plants, for the cull to pass over whole.
 *
 * A group keeps its run while it is listed and its plants fit, so a tile listed again moves no other group's plants. A free group holds none.
 */
struct TerrainPlantGroup {
    uint32_t   first            = 0;     ///< Into TerrainFrame::plants.
    uint32_t   count            = 0;     ///< Its plants' draws, from first; 0 in a free group.
    uint32_t   room             = 0;     ///< Its run's length, a power of two that first is a multiple of. No reader reads the slots past count.
    Math::AABB bounds;                   ///< In its terrain, every plant in it.
    float      maxDistance      = 0.0f;  ///< The farthest any of them is drawn.
    float      leastMaxDistance = 0.0f;  ///< The nearest any of them stops being drawn: within it of the eye, every one is.
    uint64_t   revision         = 0;     ///< Moves each time it is listed or freed, and never back.
    uint32_t   placement        = 0;     ///< Into TerrainFrame::placements; read only while it holds plants.
};

/**
 * @brief The scene's terrains as chunks and plants this frame (TerrainSystem): FrameProducts::terrain.
 *
 * The chunks are listed afresh each frame; the plants only where they change, as each group's revision and its placement's say. A terrain's chunks are listed once all it is drawn from is uploaded.
 */
struct TerrainFrame {
    std::vector<TerrainChunk>      chunks;
    PagedArray<TerrainPlantDraw>   plants;       ///< Every group's run. A slot no run has keeps what it last held. The pages never move as the array grows, and the cull keys the plants by them (TerrainPlantSpace).
    std::vector<TerrainPlantGroup> plantGroups;  ///< Every run in one, and the free groups.
    std::vector<TerrainPlacement>  placements;   ///< Per terrain, and the free ones, which no group names.
    uint32_t                       owed    = 0;  ///< What the terrains still have to make before each is drawn whole once: the chunks of one not shown, its showing, and the tiles whose plants were never grown. It rises where a terrain arrives, is given another grid or asset, or gets its first plant layer before it was drawn whole.
    uint32_t                       dropped = 0;  ///< Chunks made, ever, for a ground another replaced before they landed.
    uint32_t                       working = 0;  ///< What they still have to make of their assets as they are now: the chunks due, the tasks begun, the chunks whose tiles are still to look at, and a page of the plants' space where one is wanted. 0 once every terrain is drawn as its asset is.
};

} // namespace Vkm::Engine
