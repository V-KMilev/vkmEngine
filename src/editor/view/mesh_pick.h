#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

#include <glm/glm.hpp>

#include "vkm_physics/geometry/triangle.h"

#include "base/math/ray.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

/**
 * @brief Find where a ray first crosses the triangles of a mesh that is placed in the world.
 *
 * Both sides of a triangle count. Every triangle is tested.
 *
 * @param ray In world space.
 * @param model The mesh's world matrix. It must be invertible.
 * @param mesh In its own space.
 * @param[out] t The distance along @p ray to the nearest crossing. Written only when the result is true.
 * @return True when the ray crosses a triangle in front of its origin.
 */
inline bool rayHitsMesh(const Math::Ray& ray, const glm::mat4& model, const MeshAsset& mesh, float& t) {
    const glm::mat4 toLocal = glm::inverse(model);
    const glm::vec3 origin  = glm::vec3(toLocal * glm::vec4(ray.origin, 1.0f));
    const glm::vec3 dir     = glm::vec3(toLocal * glm::vec4(ray.direction, 0.0f));

    const size_t vertexCount = mesh.vertices.size();
    const size_t indexCount  = mesh.indices.size() - mesh.indices.size() % 3;
    float nearest = std::numeric_limits<float>::max();
    for (size_t i = 0; i < indexCount; i += 3) {
        const uint32_t a = mesh.indices[i];
        const uint32_t b = mesh.indices[i + 1];
        const uint32_t c = mesh.indices[i + 2];
        if (a >= vertexCount || b >= vertexCount || c >= vertexCount) continue;

        float hit;
        const bool crossed = Physics::rayTriangle(
            origin,
            dir,
            mesh.vertices[a].position,
            mesh.vertices[b].position,
            mesh.vertices[c].position,
            hit
        );
        if (crossed && hit >= 0.0f && hit < nearest) {
            nearest = hit;
        }
    }
    if (nearest == std::numeric_limits<float>::max()) return false;
    t = nearest;
    return true;
}

/**
 * @brief Whether a ray that has hit the box of a drawn mesh also hits the mesh itself.
 *
 * A mesh without triangles, or with a skin, whose triangles are stored in the bind pose, counts as hit.
 *
 * @param ray      In world space.
 * @param model    The mesh's world matrix. It must be invertible.
 * @param mesh     In its own space.
 * @param[in,out] t The distance to the hit on the box. It becomes the distance to the hit on the triangles when those decide.
 * @return False when the ray crosses none of the triangles.
 */
inline bool rayHitsDrawnMesh(const Math::Ray& ray, const glm::mat4& model, const MeshAsset& mesh, float& t) {
    if (!mesh.skin.empty() || mesh.indices.empty()) return true;
    return rayHitsMesh(ray, model, mesh, t);
}

} // namespace Vkm::Engine
