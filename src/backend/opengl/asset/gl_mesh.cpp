#include "asset/gl_mesh.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

#include "asset/gl_upload_id.h"
#include "resource/asset/mesh_asset.h"

namespace Vkm::Engine {

namespace {

// In the mesh's own units, seen along X, Y and Z. A triangle with no lightmap area takes none.
glm::dvec3 lightmapAreaOf(const MeshAsset& mesh, size_t first, size_t end) {
    glm::dvec3 area(0.0);
    if (mesh.lightmapUVs.empty()) return area;
    for (size_t i = first; i + 2 < end; i += 3) {
        const uint32_t ia  = mesh.indices[i];
        const uint32_t ib  = mesh.indices[i + 1];
        const uint32_t ic  = mesh.indices[i + 2];
        const glm::vec2 du = mesh.lightmapUVs[ib] - mesh.lightmapUVs[ia];
        const glm::vec2 dv = mesh.lightmapUVs[ic] - mesh.lightmapUVs[ia];
        if (du.x * dv.y - du.y * dv.x == 0.0f) continue;
        const glm::vec3& a = mesh.vertices[ia].position;
        const glm::vec3  e = mesh.vertices[ib].position - a;
        const glm::vec3  f = mesh.vertices[ic].position - a;
        area += 0.5 * glm::abs(glm::dvec3(glm::cross(e, f)));
    }
    return area;
}

constexpr uint64_t TRIANGLE_BYTES = 3 * sizeof(uint32_t);  ///< The bytes of a triangle's indices: the least piece of them put() writes, so each piece sums the lightmap area of whole triangles.

} // namespace

GLMesh::GLMesh(GLMeshPool& pool) : m_pool(pool) {}

GLMesh::GLMesh(GLMeshPool& pool, const MeshAsset& mesh) : m_pool(pool) {
    begin(mesh);
    put(mesh, UINT64_MAX);
}

GLMesh::~GLMesh() {
    m_pool.remove(m_range);
}

void GLMesh::begin(const MeshAsset& mesh) {
    m_pool.remove(m_range);
    m_range         = m_pool.reserve(mesh);
    m_uploadId      = newUploadId();
    m_bounds        = mesh.bounds;
    m_charts        = mesh.chartsOf;
    m_lightmapLeast = mesh.lightmapSide / MeshAsset::LIGHTMAP_PACK_PADDING;
    m_vertices      = 0;
    m_indices       = 0;
    m_lightmapArea  = glm::dvec3(0.0);
}

uint64_t GLMesh::least() const {
    if (m_vertices < m_range.vertexCount) return GLMeshPool::vertexBytes(m_range.layout);
    return m_indices < m_range.indexCount ? TRIANGLE_BYTES : 0;
}

uint64_t GLMesh::put(const MeshAsset& mesh, uint64_t most) {
    uint64_t done = 0;
    if (m_vertices < m_range.vertexCount) {
        const uint64_t each  = GLMeshPool::vertexBytes(m_range.layout);
        const auto     count = static_cast<uint32_t>(std::clamp<uint64_t>(most / each, 1, m_range.vertexCount - m_vertices));
        m_pool.writeVertices(mesh, m_range, m_vertices, count);
        m_vertices += count;
        done       += count * each;
    }
    if (m_vertices < m_range.vertexCount || m_indices == m_range.indexCount) return done;
    const uint64_t left = most > done ? most - done : 0;
    if (done > 0 && left < TRIANGLE_BYTES) return done;
    const auto count = static_cast<uint32_t>(std::min<uint64_t>(std::max<uint64_t>(left / TRIANGLE_BYTES, 1) * 3, m_range.indexCount - m_indices));
    m_pool.writeIndices(mesh, m_range, m_indices, count);
    m_lightmapArea += lightmapAreaOf(mesh, m_indices, m_indices + count);
    m_indices      += count;
    return done + count * sizeof(uint32_t);
}

} // namespace Vkm::Engine
