#define VKM_LOG_CATEGORY "PHYSICS"

#include "resource/collision_meshes.h"

#include <atomic>
#include <exception>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "vkm_log/logger.h"
#include "vkm_platform/threading/thread_pool.h"

#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

bool cornersInRange(const std::vector<uint32_t>& indices, size_t t, size_t vertices) {
    return indices[t * 3] < vertices && indices[t * 3 + 1] < vertices && indices[t * 3 + 2] < vertices;
}

std::vector<glm::vec3> trianglesOf(
    const std::vector<glm::vec3>& positions,
    const std::vector<uint32_t>& indices,
    const glm::vec3& scale
) {
    std::vector<glm::vec3> points;
    const size_t triangles = indices.size() / 3;
    points.reserve(triangles * 3);

    // A triangle is solid on one side only. A mirroring scale turns it inside out, so two corners are swapped back.
    const bool mirrored = scale.x * scale.y * scale.z < 0.0f;
    for (size_t t = 0; t < triangles; ++t) {
        if (!cornersInRange(indices, t, positions.size())) continue;
        for (size_t c = 0; c < 3; ++c) {
            const size_t corner = mirrored && c > 0 ? 3 - c : c;
            points.push_back(positions[indices[t * 3 + corner]] * scale);
        }
    }
    return points;
}

template<typename Entries>
void dropUnrequestedFrom(Entries& entries) {
    for (auto it = entries.begin(); it != entries.end();) {
        if (!it->second.requestedSince) {
            it = entries.erase(it);
            continue;
        }
        it->second.requestedSince = false;
        ++it;
    }
}

} // namespace

struct CollisionMeshes::Build {
    Made                  from;
    Physics::TriangleMesh triangles;    ///< Only the worker touches it until `done` is set.
    std::atomic<bool>     done{false};
};

void CollisionMeshes::request(const ResourceManager& resources, MeshHandle mesh, const glm::vec3& scale) {
    const MeshAsset* asset = resources.tryGet(mesh);
    if (!asset || asset->loading) return;
    Built& built = m_built[Source{handleOf(mesh.key), scale}];
    built.requestedSince = true;
    const Made now{asset->uid(), asset->version()};
    if (built.made == now || built.building) return;

    // A copy, as the mesh may change or be removed meanwhile.
    std::vector<glm::vec3> positions(asset->vertices.size());
    for (size_t v = 0; v < positions.size(); ++v) positions[v] = asset->vertices[v].position;
    built.building       = std::make_shared<Build>();
    built.building->from = now;
    Platform::addTask([build = built.building, positions = std::move(positions), indices = asset->indices, scale] {
        // Ends whatever throws, as the ticks wait for it.
        try {
            build->triangles = Physics::TriangleMesh(trianglesOf(positions, indices, scale));
        } catch (const std::exception& e) {
            LOG_ERROR("A collider has no triangles, as its mesh could not be built: %s", e.what());
        }
        build->done.store(true, std::memory_order_release);
    });
}

void CollisionMeshes::request(const ResourceManager& resources, TerrainHandle terrain) {
    const TerrainAsset* asset = resources.tryGet(terrain);
    if (!asset) return;
    Ground& ground = m_grounds[handleOf(terrain.key)];
    ground.requestedSince = true;
    const Made made{asset->uid(), asset->version()};
    if (ground.made == made) return;
    if (const std::string fault = findTerrainFault(*asset); !fault.empty()) {
        // Logged once while it keeps a fault: a refused terrain has no grid.
        if (ground.made.uid != made.uid || ground.resolution > 0) {
            LOG_ERROR("Terrain '%s' cannot be collided with - %s", asset->name().c_str(), fault.c_str());
        }
        ground      = {};
        ground.made = made;
        return;
    }

    std::optional<std::vector<GridRegion>> said;
    if (ground.made.uid == made.uid) said = asset->changedSince(ground.made.version);
    ground.made = made;
    if (ground.resolution != asset->resolution || ground.spacing != asset->spacing()) {
        ground.grid       = Physics::HeightGrid(asset->heights, asset->resolution, asset->spacing());
        ground.resolution = asset->resolution;
        ground.spacing    = asset->spacing();
        return;
    }
    const int last = static_cast<int>(asset->resolution) - 1;
    if (!said) said.emplace(1, GridRegion{0, 0, last, last});
    // All in one write, so that a body asleep beside the changes sleeps on (Physics::HeightGrid::write).
    std::vector<Physics::HeightGrid::Region> regions;
    for (const GridRegion& region : *said) {
        // A game's commit may name cells outside the grid.
        const glm::ivec2 from = glm::max(glm::ivec2(region.i0, region.j0), 0);
        const glm::ivec2 to   = glm::min(glm::ivec2(region.i1, region.j1), last);
        if (from.x <= to.x && from.y <= to.y) regions.push_back({glm::uvec2(from), glm::uvec2(to)});
    }
    ground.grid.write(asset->heights, regions);
}

bool CollisionMeshes::isBuilding(MeshHandle mesh, const glm::vec3& scale) const {
    const auto it = m_built.find(Source{handleOf(mesh.key), scale});
    return it != m_built.end() && it->second.building;
}

const Physics::TriangleMesh* CollisionMeshes::find(MeshHandle mesh, const glm::vec3& scale) const {
    const auto it = m_built.find(Source{handleOf(mesh.key), scale});
    return it == m_built.end() || it->second.triangles.triangleCount() == 0 ? nullptr : &it->second.triangles;
}

const Physics::HeightGrid* CollisionMeshes::find(TerrainHandle terrain) const {
    const auto it = m_grounds.find(handleOf(terrain.key));
    return it == m_grounds.end() || it->second.resolution == 0 ? nullptr : &it->second.grid;
}

void CollisionMeshes::collectBuilds() {
    for (auto& [source, built] : m_built) {
        if (!built.building || !built.building->done.load(std::memory_order_acquire)) continue;
        const std::shared_ptr<Build> build = std::move(built.building);
        built.triangles = std::move(build->triangles);
        built.made      = build->from;
    }
}

void CollisionMeshes::dropUnrequested() {
    dropUnrequestedFrom(m_built);
    dropUnrequestedFrom(m_grounds);
}

size_t collidableTriangleCount(const MeshAsset& mesh) {
    size_t count = 0;
    for (size_t t = 0; t < mesh.indices.size() / 3; ++t) {
        count += cornersInRange(mesh.indices, t, mesh.vertices.size());
    }
    return count;
}

} // namespace Vkm::Engine
