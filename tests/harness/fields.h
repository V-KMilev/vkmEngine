#pragma once

// The terrains the tests of them stand on, the edits they make, and what a frame shows of them.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "core/frame/arrival/render_readiness.h"
#include "core/frame/terrain_frame.h"
#include "core/frame/visibility.h"
#include "core/frame_context.h"
#include "ecs/component/landscape/terrain.h"
#include "ecs/component/physics/collider.h"
#include "ecs/component/physics/rigidbody.h"
#include "ecs/component/render/camera.h"
#include "ecs/component/scene/transform.h"
#include "ecs/scene.h"
#include "io/asset/engine_assets.h"
#include "resource/asset/mesh_asset.h"
#include "resource/asset/terrain_asset.h"
#include "resource/resource_manager.h"
#include "system/render/render_backend.h"
#include "system/terrain/terrain_brush.h"
#include "system/terrain/terrain_system.h"

#include "harness/backend.h"
#include "harness/game.h"
#include "harness/projects.h"
#include "harness/watch.h"

namespace Vkm::Test {

inline Engine::TerrainAsset flat(uint32_t resolution, float size) {
    Engine::TerrainAsset terrain;
    terrain.resolution = resolution;
    terrain.size       = size;
    const size_t vertices = static_cast<size_t>(resolution) * resolution;
    terrain.heights.assign(vertices, 0.0f);
    terrain.weights.assign(vertices * Engine::TerrainAsset::WEIGHTS_PER_VERTEX, 0);
    for (size_t v = 0; v < vertices; ++v) terrain.weights[v * Engine::TerrainAsset::WEIGHTS_PER_VERTEX] = 255;
    return terrain;
}

inline size_t vertex(const Engine::TerrainAsset& terrain, int i, int j) {
    return static_cast<size_t>(j) * terrain.resolution + i;
}

/// The whole grid as the region a commit changed (ResourceManager::commit); a commit with none has its chunks read again in turn.
inline Engine::GridRegion everywhere(const Engine::TerrainAsset& terrain) {
    const auto last = static_cast<int>(terrain.resolution) - 1;
    return {0, 0, last, last};
}

inline Engine::TerrainBrush::Dab dabAt(const glm::vec2& center, float radius, float hardness = 0.5f) {
    Engine::TerrainBrush::Dab dab;
    dab.center   = center;
    dab.radius   = radius;
    dab.strength = 1.0f;
    dab.hardness = hardness;
    return dab;
}

inline Engine::EntityId addGround(Engine::Scene& scene, Engine::TerrainHandle terrain) {
    const Engine::EntityId id = scene.createEntity();
    scene.add(id, Engine::Transform{});
    scene.add(id, Engine::Terrain{terrain, true});
    Engine::Rigidbody body;
    body.motion = Physics::Motion::Static;
    scene.add(id, body);
    Engine::ColliderPart part;
    part.shape = Engine::ColliderShape::Terrain;
    Engine::Collider collider;
    collider.parts = {part};
    scene.add(id, collider);
    return id;
}

/// The plants a frame lists, every group's in turn.
inline std::vector<Engine::TerrainPlantDraw> listedPlants(const Engine::TerrainFrame& frame) {
    std::vector<Engine::TerrainPlantDraw> plants;
    for (const Engine::TerrainPlantGroup& group : frame.plantGroups) {
        for (uint32_t p = group.first; p < group.first + group.count; ++p) plants.push_back(frame.plants[p]);
    }
    return plants;
}

/// The most frames a test waits on the terrains: it only ends a test whose work never ends.
inline constexpr int FRAMES_AT_MOST = 1 << 18;

/**
 * @brief A Watch that tells, by what the terrains' frame says, when they are drawn as their assets are.
 *
 * Settled on a frame that owes nothing (TerrainFrame::owed), has nothing left to make again (TerrainFrame::working), and found the assets as the frame before left them.
 */
class TerrainWatch : public Watch {
    public:
        TerrainWatch() = default;
        ~TerrainWatch() override = default;

        TerrainWatch(const TerrainWatch& other) = delete;
        TerrainWatch& operator=(const TerrainWatch& other) = delete;

        TerrainWatch(TerrainWatch && other) = delete;
        TerrainWatch& operator=(TerrainWatch && other) = delete;

    public:
        void update(Engine::FrameContext& ctx) override {
            Watch::update(ctx);
            const Engine::TerrainFrame& terrain = *ctx.terrain;
            const uint64_t revision = ctx.resources.revision();
            m_settled  = terrain.owed == 0 && terrain.working == 0 && revision == m_revision;
            m_revision = revision;
        }

        /// Whether the frame's terrains are made, their plants grown, and nothing moved since is still to be made again.
        bool isSettled() const { return m_settled; }

    private:
        uint64_t m_revision = 0;      ///< ResourceManager::revision as the last frame watched left it.
        bool     m_settled  = false;
};

/// Watch @p game's frames and its terrains, as watch() does: before run().
inline TerrainWatch& watchTerrains(Game& game) {
    return game.engine().addSystem<TerrainWatch>(Engine::SystemStage::Editor);
}

inline size_t listedCount(const Engine::TerrainFrame& frame) {
    size_t count = 0;
    for (const Engine::TerrainPlantGroup& group : frame.plantGroups) count += group.count;
    return count;
}

/// Where the plants stand, in an order of their own: the same plants listed in other runs match.
inline std::vector<glm::mat4> standing(const std::vector<Engine::TerrainPlantDraw>& plants) {
    std::vector<glm::mat4> models;
    for (const Engine::TerrainPlantDraw& plant : plants) models.push_back(plant.model);
    std::sort(models.begin(), models.end(), [](const glm::mat4& a, const glm::mat4& b) {
        return std::lexicographical_compare(&a[0][0], &a[0][0] + 16, &b[0][0], &b[0][0] + 16);
    });
    return models;
}

inline constexpr float ON_GROUND = 1e-2f;  ///< Meters: the most offGround() says of plants that stand on the ground.

/**
 * @brief How far off the ground a frame draws any plant it lists, in meters, above or below the finest level of its chunk.
 *
 * Only terrains the frame draws have a ground.
 */
inline float offGround(const Engine::ResourceManager& resources, const Engine::TerrainFrame& frame) {
    // By entity, its first chunk and how many it has: they are listed together, row by row.
    std::map<uint32_t, std::pair<size_t, int>> grounds;
    for (size_t c = 0; c < frame.chunks.size(); ++c) {
        ++grounds.emplace(frame.chunks[c].entity.slot(), std::pair(c, 0)).first->second.second;
    }
    const auto n = static_cast<int>(Engine::TerrainChunks::CELLS);
    float worst  = 0.0f;
    for (const Engine::TerrainPlantGroup& group : frame.plantGroups) {
        if (group.count == 0) continue;
        const auto ground = grounds.find(frame.placements[group.placement].entity.slot());
        if (ground == grounds.end()) continue;
        const auto [first, count] = ground->second;
        const int per = static_cast<int>(std::lround(std::sqrt(static_cast<double>(count))));
        const float size = static_cast<float>(per) * frame.chunks[first].width;
        // A group's plants stand in one chunk. One may be rounded over its edge, so their middle says which.
        glm::vec3 middle(0.0f);
        for (uint32_t p = group.first; p < group.first + group.count; ++p) {
            middle += glm::vec3(frame.plants[p].model[3]) / static_cast<float>(group.count);
        }
        const auto across = [&](float at) {
            return std::clamp(static_cast<int>((at / size + 0.5f) * static_cast<float>(per)), 0, per - 1);
        };
        const int i0 = across(middle.x) * n;
        const int j0 = across(middle.z) * n;
        const size_t chunk = first + static_cast<size_t>(j0 / n * per + i0 / n);
        const std::vector<Engine::Vertex>& vertices = resources.get(frame.chunks[chunk].levels[0]).vertices;
        for (uint32_t p = group.first; p < group.first + group.count; ++p) {
            const glm::vec3 at(frame.plants[p].model[3]);
            const float height = Engine::TerrainSurface::heightAt(per * n + 1, size, at.x, at.z, [&](int i, int j) {
                const int row = std::clamp(j - j0, 0, n);
                return vertices[static_cast<size_t>(row * (n + 1) + std::clamp(i - i0, 0, n))].position.y;
            });
            worst = std::max(worst, std::abs(height - at.y));
        }
    }
    return worst;
}

/// A terrain @p vertices a side of 1 m squares, its one layer a cube a plant, @p perSquareMeter where its density is full, and its density @p density everywhere.
inline Engine::TerrainAsset grassland(Engine::ResourceManager& resources, uint32_t vertices, float perSquareMeter, uint8_t density) {
    Engine::TerrainAsset terrain = flat(vertices, static_cast<float>(vertices - 1));
    Engine::TerrainFoliage grass;
    grass.parts.push_back({
        resources.add(engineShape(Engine::EngineShapes::CUBE), "test:tuft"),
        resources.add(Engine::MaterialAsset{}, "test:green"),
        glm::mat4(1.0f),
    });
    grass.density.assign(static_cast<size_t>(vertices) * vertices, density);
    grass.perSquareMeter = perSquareMeter;
    grass.maxDistance    = 1000.0f;
    terrain.foliage.push_back(grass);
    return terrain;
}

/// Paint @p density at the corners of tile (@p ti, @p tj)'s squares within it, so no other tile's squares read it.
inline void paintTile(Engine::TerrainAsset& terrain, uint32_t ti, uint32_t tj, uint8_t density) {
    const uint32_t n = Engine::TerrainSystem::PLANT_TILE;
    for (uint32_t j = tj * n + 1; j < (tj + 1) * n; ++j) {
        for (uint32_t i = ti * n + 1; i < (ti + 1) * n; ++i) terrain.foliage[0].density[vertex(
            terrain,
            i,
            j
        )] = density;
    }
}

/// An eye, so the cull lists what the frame draws.
inline void addEye(Engine::Scene& scene) {
    const Engine::EntityId eye = scene.createEntity();
    scene.add(eye, Engine::Transform{});
    scene.add(eye, Engine::Camera{});
}

/// The plants' slots the frame's cull lists to draw, camera or not.
inline std::set<uint32_t> drawnPlants(const Engine::FrameContext& frame) {
    std::set<uint32_t> drawn;
    for (const uint32_t o : frame.visibility->objects.scene) {
        if (o < frame.terrain->plants.size()) drawn.insert(o);
    }
    return drawn;
}

/// The plants' slots of every group listed where its terrain shows: what the cull is to draw.
inline std::set<uint32_t> listedSlots(const Engine::TerrainFrame& frame) {
    std::set<uint32_t> slots;
    for (const Engine::TerrainPlantGroup& group : frame.plantGroups) {
        if (group.count == 0 || !frame.placements[group.placement].shown) continue;
        for (uint32_t p = group.first; p < group.first + group.count; ++p) slots.insert(p);
    }
    return slots;
}

/// A backend that draws nothing and owes an upload for good: each frame it takes the graph's meshes, its textures, both or neither, as let, at their versions then.
class Uploader : public BlankBackend {
    public:
        Uploader() = default;
        ~Uploader() override = default;

        Uploader(const Uploader& other) = delete;
        Uploader& operator=(const Uploader& other) = delete;

        Uploader(Uploader && other) = delete;
        Uploader& operator=(Uploader && other) = delete;

    public:
        void take(bool meshes, bool textures) {
            m_takesMeshes   = meshes;
            m_takesTextures = textures;
        }

        /// Take an asset in @p frames frames, as one going up in pieces: it is held once it has stood at one version that long, and one changed meanwhile begins again.
        void takeIn(int frames) { m_frames = frames; }

        void render(const Engine::RenderView&, const Engine::ResourceManager& resources) override {
            if (m_takesMeshes) takeAll<Engine::MeshAsset>(resources, m_meshes);
            if (m_takesTextures) takeAll<Engine::TextureAsset>(resources, m_textures);
        }
        bool isUploaded(const Engine::Handle<Engine::TextureAsset>& texture, uint64_t version) const override {
            return holds(m_textures, texture.key, version);
        }
        bool isUploaded(const Engine::Handle<Engine::MeshAsset>& mesh, uint64_t version) const override {
            return holds(m_meshes, mesh.key, version);
        }
        Engine::RenderReadiness readiness() const override {
            Engine::RenderReadiness owing;
            owing.uploads = 1;
            return owing;
        }

    private:
        static uint64_t keyOf(Engine::StorageIndex key) { return (uint64_t{key.index} << 32) | key.generation; }

        /// A version of an asset, and the frames it has been taken in.
        struct Copy {
            uint64_t version = 0;
            int      frames  = 0;
        };

        using Copies = std::map<uint64_t, Copy>;  ///< By handle.

        template <typename T>
        static void takeAll(const Engine::ResourceManager& resources, Copies& taken) {
            resources.forEachOfType<T>([&](const Engine::Handle<T>& handle, const T& asset) {
                Copy& copy = taken[keyOf(handle.key)];
                copy = {asset.version(), copy.version == asset.version() ? copy.frames + 1 : 1};
            });
        }

        bool holds(const Copies& taken, Engine::StorageIndex key, uint64_t version) const {
            const auto it = taken.find(keyOf(key));
            return it != taken.end() && it->second.version == version && it->second.frames >= m_frames;
        }

    private:
        Copies m_meshes;
        Copies m_textures;
        int    m_frames = 1;  ///< takeIn().

        bool m_takesMeshes   = false;
        bool m_takesTextures = false;
};

} // namespace Vkm::Test
