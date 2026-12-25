#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <vector>

#include <glm/glm.hpp>

namespace Vkm::Physics {
class TriangleMesh;
}

namespace Vkm::Engine {

/**
 * @brief The edges that show the shape of a mesh: those where its surface ends or takes a sharp turn.
 *
 * @param corners Three for each triangle. Triangles that meet hold the corners they share to the bit.
 * @param most    The most edges to give. Of more, the longest and sharpest are given.
 * @return Two ends for each edge, as DebugDraw::segments() takes them. Each edge comes once, in no order.
 */
std::vector<glm::vec3> shapeEdges(const std::vector<glm::vec3>& corners, size_t most);

/**
 * @brief The edges that each mesh collider is drawn with.
 *
 * They are worked out on the thread pool, once for each mesh.
 */
class MeshEdges {
    public:
        static constexpr size_t MAX_EDGES = 2048;  ///< The most that one mesh is drawn with.

    public:
        MeshEdges()  = default;
        ~MeshEdges() = default;

        MeshEdges(const MeshEdges& other) = delete;
        MeshEdges& operator=(const MeshEdges& other) = delete;

        MeshEdges(MeshEdges && other) = delete;
        MeshEdges& operator=(MeshEdges && other) = delete;

    public:
        /**
         * @brief The edges of @p mesh, as shapeEdges() gives them.
         *
         * @param mesh The first call for a mesh starts the work.
         * @return Empty until the work is done. Good until dropUnused().
         */
        const std::vector<glm::vec3>& of(const Physics::TriangleMesh& mesh);

        /// Drop the edges of every mesh that of() was not called for since the last call.
        void dropUnused();

    private:
        /// The edges of one mesh, which a thread of the pool works out.
        struct Build;

        struct Entry {
            std::shared_ptr<Build> build;
            bool                   used = false;  ///< Since the last dropUnused().
        };

    private:
        std::map<uint64_t, Entry> m_entries;  ///< By Physics::TriangleMesh::serial().
};

} // namespace Vkm::Engine
