#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include <glm/glm.hpp>

#include "vkm_physics/geometry/triangle.h"

#include "base/math/ray.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

/// Which sides of a surface a ray meets.
enum class Faces {
    Both,
    Front  ///< Not the back, which a ray meets as it comes out of a thing.
};

/// Where a ray has met a surface.
struct MeshHit {
    float     t = 0.0f;      ///< The distance along the ray.
    glm::vec3 normal{0.0f};  ///< Of the surface, of unit length, toward its front.
};

/**
 * @brief Find where a ray first crosses the triangles of a mesh that is placed in the world.
 *
 * Every triangle is tested.
 *
 * @param ray In world space.
 * @param model The mesh's world matrix.
 * @param mesh In its own space.
 * @param[out] hit The nearest crossing. Written only when the result is true.
 * @param faces Which sides of a triangle count.
 * @return True when the ray crosses a triangle in front of its origin.
 */
inline bool rayHitsMesh(
    const Math::Ray& ray,
    const glm::mat4& model,
    const MeshAsset& mesh,
    MeshHit& hit,
    Faces faces = Faces::Both
) {
    // The triangles go into the world, as a mesh scaled to zero on an axis has no space to bring the ray into.
    std::vector<glm::vec3> placed;
    placed.reserve(mesh.vertices.size());
    for (const Vertex& vertex : mesh.vertices) placed.emplace_back(model * glm::vec4(vertex.position, 1.0f));

    // A mirrored mesh winds its triangles the other way round.
    const float side = glm::determinant(glm::mat3(model)) < 0.0f ? -1.0f : 1.0f;
    const auto frontOf = [&](size_t first) {
        const glm::vec3& corner = placed[mesh.indices[first]];
        const glm::vec3 toB     = placed[mesh.indices[first + 1]] - corner;
        const glm::vec3 toC     = placed[mesh.indices[first + 2]] - corner;
        return side * glm::normalize(glm::cross(toB, toC));
    };
    const auto counts = [&](size_t first) {
        return faces == Faces::Both || glm::dot(frontOf(first), ray.direction) < 0.0f;
    };

    const size_t indexCount = mesh.indices.size() - mesh.indices.size() % 3;
    size_t first = 0;
    float nearest = std::numeric_limits<float>::max();
    for (size_t i = 0; i < indexCount; i += 3) {
        const uint32_t a = mesh.indices[i];
        const uint32_t b = mesh.indices[i + 1];
        const uint32_t c = mesh.indices[i + 2];
        if (a >= placed.size() || b >= placed.size() || c >= placed.size()) continue;

        float t;
        const bool crossed = Physics::rayTriangle(ray.origin, ray.direction, placed[a], placed[b], placed[c], t);
        if (crossed && t >= 0.0f && t < nearest && counts(i)) {
            nearest = t;
            first   = i;
        }
    }
    if (nearest == std::numeric_limits<float>::max()) return false;
    hit = {nearest, frontOf(first)};
    return true;
}

/**
 * @brief Whether a ray that has hit the box of a drawn mesh also hits the mesh itself.
 *
 * A mesh without triangles, or with a skin, whose triangles are stored in the bind pose, counts as hit.
 *
 * @param ray      In world space.
 * @param model    The mesh's world matrix.
 * @param mesh     In its own space.
 * @param[in,out] hit The hit on the box. It becomes the hit on the triangles when those decide.
 * @param faces    Which sides of the box or of a triangle count.
 * @return False when the ray crosses none of the triangles, or meets no side that counts.
 */
inline bool rayHitsDrawnMesh(
    const Math::Ray& ray,
    const glm::mat4& model,
    const MeshAsset& mesh,
    MeshHit& hit,
    Faces faces = Faces::Both
) {
    if (mesh.skin.empty() && !mesh.indices.empty()) return rayHitsMesh(ray, model, mesh, hit, faces);
    return faces == Faces::Both || glm::dot(hit.normal, ray.direction) < 0.0f;
}

} // namespace Vkm::Engine
