#include "system/physics/authoring/collider_fit.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_physics/geometry/triangle.h"

#include "resource/asset/mesh_asset.h"
#include "resource/collision_meshes.h"
#include "resource/resource_manager.h"

namespace Vkm::Engine {

namespace {

constexpr float CROSSING_MERGE_FRACTION = 1e-3f;  ///< Two hits closer than this share of a cell are one surface hit twice.

// At least MIN_SIZE thick. What that adds goes toward the side in @p behind, or to both sides where that is 0 (behindFaces).
ColliderPart boxSpanning(
    const glm::vec3& lo,
    const glm::vec3& hi,
    const glm::vec3& scale,
    const glm::vec3& behind = glm::vec3(0.0f)
) {
    ColliderPart box;
    const glm::vec3 half = (hi - lo) * 0.5f * glm::abs(scale);

    box.halfExtents = glm::max(half, glm::vec3(Physics::MIN_SIZE));
    box.center      = (lo + hi) * 0.5f * scale + behind * glm::sign(scale) * (box.halfExtents - half);
    return box;
}

// For each axis, the side that most faces look away from, -1 or 1, or 0 when the mesh is seen from both.
glm::vec3 behindFaces(const MeshAsset& mesh) {
    glm::vec3 facing(0.0f), area(0.0f);
    for (std::size_t i = 0; i + 3 <= mesh.indices.size(); i += 3) {
        const glm::vec3& a     = mesh.vertices[mesh.indices[i + 0]].position;
        const glm::vec3& b     = mesh.vertices[mesh.indices[i + 1]].position;
        const glm::vec3& c     = mesh.vertices[mesh.indices[i + 2]].position;
        const glm::vec3 normal = glm::cross(b - a, c - a);
        facing += normal;
        area   += glm::abs(normal);
    }
    glm::vec3 behind(0.0f);
    for (int axis = 0; axis < 3; ++axis) {
        if (std::abs(facing[axis]) > 0.5f * area[axis]) behind[axis] = facing[axis] > 0.0f ? -1.0f : 1.0f;
    }
    return behind;
}

struct ScanGrid {
    glm::vec3 min{0.0f};
    glm::vec3 cell{0.0f};
    glm::vec3 scale{1.0f};      ///< For each box (boxSpanning).
    float     mergeEps = 0.0f;  ///< Crossings closer than this count as one.
};

// An edge shared by two triangles is hit twice, and counted twice it would swap inside and outside.
std::vector<float> crossingsAlongX(const MeshAsset& mesh, const glm::vec3& origin, float mergeEps) {
    const glm::vec3 dir(1.0f, 0.0f, 0.0f);
    std::vector<float> xs;
    for (std::size_t i = 0; i + 3 <= mesh.indices.size(); i += 3) {
        const glm::vec3& a = mesh.vertices[mesh.indices[i + 0]].position;
        const glm::vec3& b = mesh.vertices[mesh.indices[i + 1]].position;
        const glm::vec3& c = mesh.vertices[mesh.indices[i + 2]].position;
        float t = 0.0f;
        if (Physics::rayTriangle(origin, dir, a, b, c, t)) xs.push_back(origin.x + t);
    }
    std::sort(xs.begin(), xs.end());

    std::size_t w = 0;
    for (std::size_t r = 0; r < xs.size(); ++r) {
        if (w == 0 || xs[r] - xs[w - 1] > mergeEps) xs[w++] = xs[r];
    }
    xs.resize(w);
    return xs;
}

// The cells from lo up to hi in Y and Z, filled along X from x0 to x1.
struct Stretch {
    glm::ivec2 lo{0};
    glm::ivec2 hi{0};
    float      x0 = 0.0f;
    float      x1 = 0.0f;
};

std::vector<Stretch> fillColumn(const MeshAsset& mesh, const ScanGrid& grid, int iy, int iz) {
    const glm::vec3 origin(
        grid.min.x - grid.cell.x,
        grid.min.y + (static_cast<float>(iy) + 0.5f) * grid.cell.y,
        grid.min.z + (static_cast<float>(iz) + 0.5f) * grid.cell.z
    );
    const std::vector<float> xs = crossingsAlongX(mesh, origin, grid.mergeEps);

    std::vector<Stretch> filled;
    for (std::size_t k = 0; k + 1 < xs.size(); k += 2) {
        if (xs[k + 1] - xs[k] < grid.mergeEps) continue;
        filled.push_back({{iy, iz}, {iy + 1, iz + 1}, xs[k], xs[k + 1]});
    }
    return filled;
}

// One stretch for each run of neighbors along an axis of the cells, 0 for Y and 1 for Z, that are alike in the rest.
std::vector<Stretch> joinedAlong(int axis, const std::vector<Stretch>& filled, float mergeEps) {
    const int across = 1 - axis;
    std::vector<Stretch> joined;
    for (const Stretch& next : filled) {
        const auto before = std::find_if(joined.begin(), joined.end(), [&](const Stretch& run) {
            return run.hi[axis] == next.lo[axis]
                && run.lo[across] == next.lo[across]
                && run.hi[across] == next.hi[across]
                && std::abs(run.x0 - next.x0) <= mergeEps
                && std::abs(run.x1 - next.x1) <= mergeEps;
        });
        if (before == joined.end()) joined.push_back(next);
        else before->hi[axis] = next.hi[axis];
    }
    return joined;
}

ColliderPart boxOver(const ScanGrid& grid, const Stretch& filled) {
    const glm::vec2 corner(grid.min.y, grid.min.z);
    const glm::vec2 cell(grid.cell.y, grid.cell.z);
    const glm::vec3 lo(filled.x0, corner + glm::vec2(filled.lo) * cell);
    const glm::vec3 hi(filled.x1, corner + glm::vec2(filled.hi) * cell);
    return boxSpanning(lo, hi, grid.scale);
}

} // namespace

std::vector<ColliderPart> fitBoxesToMesh(const MeshAsset& mesh, int detail, const glm::vec3& scale) {
    detail = std::clamp(detail, 1, COLLIDER_FIT_MAX_DETAIL);

    const glm::vec3 bmin = mesh.bounds.min;
    const glm::vec3 bmax = mesh.bounds.max;
    const glm::vec3 ext  = bmax - bmin;

    // A mesh with an index past its vertices gets its bounding box.
    const uint32_t vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    for (uint32_t idx : mesh.indices) {
        if (idx >= vertexCount) return { boxSpanning(bmin, bmax, scale) };
    }
    if (detail <= 1 || mesh.indices.size() < 3
        || ext.x <= 0.0f || ext.y <= 0.0f || ext.z <= 0.0f) {
        return { boxSpanning(bmin, bmax, scale, behindFaces(mesh)) };
    }

    ScanGrid grid;
    grid.min      = bmin;
    grid.cell     = ext / static_cast<float>(detail);
    grid.scale    = scale;
    grid.mergeEps = grid.cell.x * CROSSING_MERGE_FRACTION;

    std::vector<Stretch> filled;
    for (int iy = 0; iy < detail; ++iy) {
        for (int iz = 0; iz < detail; ++iz) {
            const std::vector<Stretch> column = fillColumn(mesh, grid, iy, iz);
            filled.insert(filled.end(), column.begin(), column.end());
        }
    }
    if (filled.empty()) {
        return { boxSpanning(bmin, bmax, scale, behindFaces(mesh)) };
    }
    filled = joinedAlong(0, joinedAlong(1, filled, grid.mergeEps), grid.mergeEps);

    std::vector<ColliderPart> boxes;
    boxes.reserve(filled.size());
    for (const Stretch& stretch : filled) boxes.push_back(boxOver(grid, stretch));
    return boxes;
}

namespace {

glm::vec3 signedAtLeast(const glm::vec3& scale, float least) {
    glm::vec3 sized;
    for (int axis = 0; axis < 3; ++axis) {
        sized[axis] = std::copysign(std::max(std::abs(scale[axis]), least), scale[axis]);
    }
    return sized;
}

} // namespace

std::vector<ColliderPart> rescaleParts(
    std::vector<ColliderPart> parts,
    const glm::vec3& from,
    const glm::vec3& to
) {
    glm::vec3 change(1.0f);
    for (int axis = 0; axis < 3; ++axis) {
        if (from[axis] != 0.0f) change[axis] = to[axis] / from[axis];
    }
    if (change == glm::vec3(1.0f)) return parts;

    const glm::vec3 size  = glm::abs(change);
    const float     girth = std::sqrt(size.x * size.z);
    const glm::vec3 least(Physics::MIN_SIZE);

    for (ColliderPart& part : parts) {
        if (part.shape == ColliderShape::Terrain) continue;
        // What the radius gains is taken from the straight part, so that the total height is right.
        const float radius = std::max(part.radius * girth, Physics::MIN_SIZE);
        const float rest   = part.radius * size.y - radius;

        part.center      *= change;
        part.halfExtents  = glm::max(part.halfExtents * size, least);
        part.meshScale    = signedAtLeast(part.meshScale * change, MIN_MESH_SCALE);
        part.halfHeight   = std::max(part.halfHeight * size.y + rest, 0.0f);
        part.radius       = radius;
    }
    return parts;
}

uint32_t addMeshCollider(
    const ResourceManager& resources,
    Collider& collider,
    MeshHandle mesh,
    const glm::vec3& scale
) {
    const MeshAsset* asset = resources.tryGet(mesh);
    const auto triangles   = static_cast<uint32_t>(asset ? collidableTriangleCount(*asset) : 0);
    if (triangles == 0) return 0;

    ColliderPart part;
    part.shape     = ColliderShape::Mesh;
    part.mesh      = mesh;
    part.meshScale = scale;
    collider.parts.push_back(part);
    return triangles;
}

} // namespace Vkm::Engine
