#pragma once

#include <cstdint>
#include <string>

#include <glm/glm.hpp>

#include "asset/gl_mesh_pool.h"
#include "base/math/aabb.h"

namespace Vkm::Engine {

struct MeshAsset;

/**
 * @brief GPU copy of a mesh: its range in a GLMeshPool, which outlives it.
 *
 * A skinned mesh carries its rig binding in a second stream (ATTR_BONES, ATTR_WEIGHTS).
 */
class GLMesh {
    public:
        /// Hold no mesh yet: begin() places one in @p pool, which outlives this.
        explicit GLMesh(GLMeshPool& pool);

        /// Upload @p mesh whole into @p pool, which outlives this.
        GLMesh(GLMeshPool& pool, const MeshAsset& mesh);
        ~GLMesh();

        GLMesh(const GLMesh& other) = delete;
        GLMesh& operator=(const GLMesh& other) = delete;

        GLMesh(GLMesh && other) = delete;
        GLMesh& operator=(GLMesh && other) = delete;

    public:
        /// Place @p mesh in the pool with none of it written, in place of the one held: put() writes it a piece at a time, and it is not drawn until written().
        void begin(const MeshAsset& mesh);

        /// The bytes of the least piece put() writes next: a vertex with its second stream while vertices are left, then a triangle's indices; none once written().
        uint64_t least() const;

        /**
         * @brief Write the next piece of @p mesh within @p most, a vertex or a triangle at the least, its vertices before its indices.
         *
         * @param mesh The geometry begin() took, unchanged since.
         * @param most The bytes it may write.
         * @return The bytes it wrote: least() at the fewest, none once written().
         */
        uint64_t put(const MeshAsset& mesh, uint64_t most);

        /// Whether all of it is written.
        bool written() const { return m_vertices == m_range.vertexCount && m_indices == m_range.indexCount; }

        /// Draw once, for a program with no instance attribute.
        void draw() const { m_pool.draw(m_range); }

        /**
         * @brief The command drawing @p instances of this mesh from entry @p baseInstance of an instance list, whose uints are read at location 4 with divisor 1.
         *
         * @param instances    Instances to draw.
         * @param baseInstance First entry of the instance list this command reads.
         * @return The record for GLDrawList's command list.
         */
        Vkm::OpenGL::DrawElementsIndirectCommand command(uint32_t instances, uint32_t baseInstance) const {
            return {
                m_range.indexCount,
                instances,
                m_range.firstIndex,
                static_cast<int32_t>(m_range.firstVertex),
                baseInstance
            };
        }

        /// The triangles a draw of it rasterizes.
        uint32_t triangles() const { return m_range.indexCount / 3; }

        /// The vertex streams it carries.
        VertexLayout layout() const { return m_range.layout; }

        /// The pool's page it lives in; meshes of one page go out in one multi-draw.
        uint32_t page() const { return m_range.page; }

        /// The pool it lives in, whose vertex arrays a multi-draw of it binds.
        const GLMeshPool& pool() const { return m_pool; }

        /**
         * @brief Whether this mesh carries a rig binding at locations 8 and 9; the program is chosen from it.
         *
         * @return True for the skinned layout.
         */
        bool isSkinned() const { return m_range.layout == VertexLayout::Skinned; }

        /**
         * @brief Which upload these buffers hold, unique across every upload of every kind (newUploadId).
         *
         * New at each begin(), so a cache of a mesh's shape keys on it, not on the handle.
         *
         * @return The upload id, never zero once begun.
         */
        uint64_t uploadId() const { return m_uploadId; }

        /**
         * @brief The surface its lightmap holds (MeshAsset::lightmapUVs), seen along X, Y and Z, in its own units: what a lightmap is sized by.
         *
         * Zero when it carries none.
         *
         * @return The areas, model space.
         */
        glm::vec3 lightmapArea() const { return m_lightmapArea; }

        /// Whether it carries lightmap coordinates a lightmap can be read through.
        bool lightmapped() const { return m_lightmapArea != glm::dvec3(0.0); }

        /// The least side of its lightmap, in texels, that keeps a texel between its charts.
        uint32_t lightmapLeast() const { return m_lightmapLeast; }

        /// The mesh its lightmap coordinates were made for (MeshAsset::chartsOf).
        const std::string& charts() const { return m_charts; }

        /// Its box in its own space (MeshAsset::bounds), as uploaded.
        const Math::AABB& bounds() const { return m_bounds; }

        /**
         * @brief Whether a lightmap baked for @p given can be read through this mesh: it is @p given, or its lightmap coordinates lie on @p given's charts (MeshAsset::chartsOf).
         *
         * @param given The mesh an object was given, which its lightmap is baked for.
         * @return False for a mesh unwrapped on its own, or one with no lightmap coordinates.
         */
        bool readsChartsOf(const GLMesh& given) const {
            return this == &given || (lightmapped() && !m_charts.empty() && m_charts == given.m_charts);
        }

    private:
        GLMeshPool& m_pool;
        MeshRange   m_range;
        uint64_t    m_uploadId      = 0;
        Math::AABB  m_bounds;
        std::string m_charts;             ///< MeshAsset::chartsOf as uploaded.
        uint32_t    m_lightmapLeast = 0;
        uint32_t    m_vertices      = 0;  ///< Of m_range's, those written,
        uint32_t    m_indices       = 0;  ///< and its indices.
        glm::dvec3  m_lightmapArea{0.0};  ///< See lightmapArea(): of the triangles written.
};

} // namespace Vkm::Engine
